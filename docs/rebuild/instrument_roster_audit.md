# Per-instrument audit: all 16 + removed 3 (144e131 vs ffdc4a2)

Full reports: [Subagent_7.md](file:///Users/nickpaolino/.gemini/antigravity/brain/9aed573c-101f-4a4b-bf55-c71311813a95/scratch/Subagent_7.md) · [Subagent_8.md](file:///Users/nickpaolino/.gemini/antigravity/brain/9aed573c-101f-4a4b-bf55-c71311813a95/scratch/Subagent_8.md) · [Subagent_9.md](file:///Users/nickpaolino/.gemini/antigravity/brain/9aed573c-101f-4a4b-bf55-c71311813a95/scratch/Subagent_9.md) · [Subagent_10.md](file:///Users/nickpaolino/.gemini/antigravity/brain/9aed573c-101f-4a4b-bf55-c71311813a95/scratch/Subagent_10.md)

Measurements are host-only: CPU and draw figures are ratios against stock, not device cycles.

## New cross-cutting findings

| Pri | Finding | Evidence |
|---|---|---|
| **P1** | **Race between the two cores in the mod-envelope path.** `voice_block_job` calls `def->block()` once per voice. That rewrites the instrument's *global* knob struct while the other core renders voices that read the same struct. One voice's modulated knobs leak into other voices. This affects PIP, LAVA, KNOT, INK, TURBO and likely every instrument built the same way. | synth.c:1678-1697 |
| **P1** | **The screen code got far heavier.** Draw time vs stock: KNOT 20.6×, LAVA 15.6×, ACID 12×, PIP 6×, INK 4.3×, TIDE 3.1×, COZY/ORBIT/HAUNT ≈2.7×, URCHIN 2.3×. BUSH takes 829 µs per frame. This likely explains the screen freezes on the device. | harness draw timings |
| P1 | **HAUNT Easter egg:** holding any tritone for 1 s triggers an inverted strobe that covers about 55% of the screen. | inst_haunt.c:269-330 |
| P1 | **ORBIT:** the LFO phase `spin_ph` is shared with the drawing code. The screen redraw changes the sound by about −1 dB. | inst_orbit.c:19,252,33,498 |
| P2 | **Easter eggs fire during normal playing:** LAVA on bass lines; KNOT, INK and SLAB on arps or 16th notes; ACID during acid lines. Arp notes count as notes played by hand. | internal.h:239 |
| P2 | **The algorithm gain table was never re-measured** after algorithms were replaced (+4 dB on KNOT slots 2 and 6, −3 dB on TURBO slots 4 and 7). The new 9th slots are 19–27 dB quieter than the rest. | synth.c:24-41 |
| P2 | **TILT's draw code plays a sound** (`eng_cue`), so the UI triggers audio directly. | inst_tilt.c:691 |

**Conflict resolved:** Subagent 10 said sequencer-played BONK is not darker. It is. The engine-wide velocity low-pass (synth.c:258-261, applied at :2115-2119) runs on every voice, BONK included. Velocity 100 gives a cutoff of about 5.8 kHz.

## Roster

| # | Instrument | Worst issue | Draft verdict | Genre fit |
|---|---|---|---|---|
| 0 | COZY | Draw 2.7×; RADIO visuals left on TAPE STR | KEEP | House and hip-hop keys |
| 1 | ORBIT | `spin_ph` race; −4 dB | SALVAGE | Techno |
| 2 | KOI | MICRO PING −4.6 dB | KEEP | House and techno |
| 3 | HAUNT | Tritone strobe egg; −5 dB; CPU +44% | SALVAGE | Techno |
| 4 | TIDE | ABYSS lost; draw 3.1×; chorus forced on | SALVAGE | House and techno |
| 5 | PIP | OPL2 quantiser noise (38% of energy >10 kHz); HYPER +30 cents | SALVAGE | Niche |
| 6 | BONK | Live vs sequencer level/pitch mismatch; ENV/LFO pages and p-locks never reach the sound; WOOD/TIN/TABLA/ZAP lost | SALVAGE | Core drums |
| 7 | URCHIN | 8–14 dB quiet; one global FM page; detuned presets | REWRITE | House and techno |
| 8 | ACID | Draw 12×; velocity 100 kills accent | SALVAGE | Techno and house |
| 9 | LAVA | Draw 15.6×; egg fires on bass lines | KEEP sound, REWRITE screen | Techno and hip-hop bass |
| 10 | KNOT | Draw 20.6×; stale gains | KEEP sound, REWRITE screen | House |
| 11 | INK | Slot labelled "THEREMIN" plays WHISTLE; DC offset | KEEP | Leads |
| 12 | TURBO | KEYS and MALL lost; slots 4 and 7 −3 dB | SALVAGE + RESTORE KEYS | Techno and house |
| 13 | TILT | Release click on GABBER; sound triggered from draw code | KEEP | All three |
| 14 | SLAB ("STAB") | Egg on 16th notes; post-effect state shared between parts | KEEP | House and hip-hop |
| 15 | BUSH | Stack ≈3,000 B (core-2 limit 2,816); shared patch unlocked across cores | KEEP after fixes | Techno |
| — | TWANG | Removed | RESTORE | Hip-hop and house |
| — | PLUNK | Removed | RESTORE | Hip-hop and house |
| — | BARD | Removed | CUT | Weak fit |

Restoring TWANG and PLUNK means bringing back about 186 KiB of sample data (smp_data.c 164,672 B + plunk_data.c 26,668 B). Stock had only about 55 KB of headroom, so this conflicts with the Flash budget. That is decided in Q5.
