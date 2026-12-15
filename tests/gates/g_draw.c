/* Gate: per-instrument draw time. Each instrument's draw() over 600 frames of a playing note (mean and worst frame),
 * plus the full h1_frame() with that instrument in hand. Host-machine times are normalised by a fixed calibration loop,
 * so tests/draw_baseline.txt (recorded on stock) can be compared on any machine: draw must be < 1.5x the baseline.
 *   g_draw BASELINE_FILE [--record] */
#include "gate_common.h"

#define F 600
static double calib(void)
{
    double best = 1e30;
    int r, i;
    for (r = 0; r < 5; r++) {
        volatile float x = 1.0f;
        double t = now_ns();
        for (i = 0; i < 4000000; i++) x = x * 0.9999999f + 0.0001f;
        t = now_ns() - t;
        if (t < best) best = t;
    }
    return best / 4e6;                           /* ns per iteration */
}

static void measure(int inst, double *mean_us, double *max_us)
{
    static Vis vis;
    static f32 sc[512];
    static uint32_t rng = 1;
    const InstDef *d = insts[inst];
    double best = 1e30, worst = 0;
    int rep, f, k;
    for (rep = 0; rep < 3; rep++) {
        double t = 0, mx = 0;
        memset(&vis, 0, sizeof vis);
        vis.scope = sc; vis.rng = &rng; vis.dt = 1 / 60.f; vis.level = 0.5f;
        vis.v[0].on = 1; vis.v[0].gate = 1; vis.v[0].note = 60; vis.v[0].vel = 127; vis.v[0].pitch = 60;
        vis.v[0].env = 0.8f; vis.v[0].serial = 1; vis.notes = 1; vis.hand = 1; vis.hand_pitch = 60; vis.last_pitch = 60;
        for (f = 0; f < F; f++) {
            double a, dd;
            vis.t = f / 60.f; vis.enter = vis.t; vis.fresh = f == 0; vis.beat = fmodf(vis.t * 2, 1);
            vis.k[0] = 0.35f; vis.k[1] = 0.5f; vis.k[2] = 0.5f; vis.k[3] = 0.3f;
            for (k = 0; k < 512; k++) sc[k] = sinf(k * 0.1f + f);
            if (f % 30 == 0) { vis.v[0].serial++; vis.notes++; vis.hand++; }
            a = now_ns();
            d->draw(&vis);
            dd = now_ns() - a;
            t += dd;
            if (dd > mx) mx = dd;
        }
        if (t / F < best) best = t / F;
        if (mx > worst) worst = mx;
    }
    *mean_us = best / 1000.0;
    *max_us = worst / 1000.0;
}

static double frame_cost(int inst)
{
    double best = 1e30;
    int rep, i;
    gate_select(inst, 0);
    h1_midi(0x90, 60, 127);
    for (rep = 0; rep < 3; rep++) {
        double t = now_ns();
        uint32_t ms = 5000u + (uint32_t)rep * 100000u;
        for (i = 0; i < 300; i++) { gate_render(NULL, NULL, 735); h1_frame(ms += 17); }
        t = now_ns() - t;
        if (t / 300 < best) best = t / 300;
    }
    return best / 1000.0;
}

int main(int argc, char **argv)
{
    const char *bf = argc > 1 ? argv[1] : NULL;
    int record = argc > 2 && !strcmp(argv[2], "--record");
    double cal = calib(), bm[NINST], bx[NINST], bc[NINST];
    char name[NINST][16];
    int inst, have = 0;
    FILE *fp;
    if (bf && !record && (fp = fopen(bf, "r"))) {
        char line[128], nm[32];
        double calb, m, x, c;
        while (fgets(line, sizeof line, fp)) {
            if (sscanf(line, "calib %lf", &calb) == 1) { have = 1; cal = cal / calb; /* machine speed ratio */ break; }
        }
        rewind(fp);
        if (have) {
            memset(bm, 0, sizeof bm);
            while (fgets(line, sizeof line, fp))
                if (sscanf(line, "%31s %lf %lf %lf", nm, &m, &x, &c) == 4)
                    for (inst = 0; inst < NINST; inst++)
                        if (!strcmp(nm, inst_name(inst))) { bm[inst] = m; bx[inst] = x; bc[inst] = c; }
        }
        fclose(fp);
    } else cal = cal;                           /* record / no baseline: raw */
    if (!have) { /* cal stays raw ns; used only for the record header */ }
    {
        double raw = calib();
        for (inst = 0; inst < NINST; inst++) {
            double m, x, fc;
            snprintf(name[inst], sizeof name[inst], "%s", inst_name(inst));
            measure(inst, &m, &x);
            fc = frame_cost(inst);
            printf("INFO draw:%s mean_us=%.2f max_us=%.1f h1_frame_us=%.1f\n", name[inst], m, x, fc);
            if (record) {
                bm[inst] = m; bx[inst] = x; bc[inst] = fc;
            } else if (have && bm[inst] > 0) {
                double scale = cal;              /* this machine / baseline machine */
                double allowed = bm[inst] * scale * 1.5 + 1.0;          /* +1 us: timer noise floor */
                double allowed_f = bc[inst] * scale * 1.5 + 5.0;
                gate_result(m <= allowed, "draw", name[inst], "mean_us", m);
                gate_result(fc <= allowed_f, "frame", name[inst], "h1_frame_us", fc);
            }
        }
        if (record && bf && (fp = fopen(bf, "w"))) {
            fprintf(fp, "# stock draw-time baseline (host, %s): inst mean_us max_us h1_frame_us\ncalib %.6f\n", __DATE__, raw);
            for (inst = 0; inst < NINST; inst++) fprintf(fp, "%s %.3f %.2f %.2f\n", name[inst], bm[inst], bx[inst], bc[inst]);
            fclose(fp);
            printf("INFO draw:baseline written to %s\n", bf);
        } else if (!have && !record)
            printf("SKIP draw:compare no baseline file (run with --record on stock)\n");
    }
    return 0;
}
