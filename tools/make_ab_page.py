#!/usr/bin/env python3
"""Generate docs/rebuild/DSP_AB_AUDITION_V08.html from audio_ab/wave0_base + any audio_ab/waveN_new folders."""
import json
import os
import sys

ROOT = "/Users/nickpaolino/bob-os-push/docs/rebuild"
AB_DIR = os.path.join(ROOT, "audio_ab")
BASE_DIR = os.path.join(AB_DIR, "wave0_base")
OUT_HTML = os.path.join(ROOT, "DSP_AB_AUDITION_V08.html")

with open(os.path.join(BASE_DIR, "wave0_metrics.json"), "r") as f:
    base_data = json.load(f)

# Discover any new wave metrics (audio_ab/waveN_new/metrics.json)
new_map = {}
extra_new = []
for name in sorted(os.listdir(AB_DIR)):
    p = os.path.join(AB_DIR, name)
    mj = os.path.join(p, "metrics.json")
    if name != "wave0_base" and os.path.isdir(p) and os.path.isfile(mj):
        with open(mj, "r") as f:
            nd = json.load(f)
        for c in nd.get("clips", []):
            c["rel_wav"] = f"audio_ab/{name}/{c['id']}.wav"
            c["batch"] = name
            new_map[c["id"]] = c

base_ids = set()
clips = []
for c in base_data["clips"]:
    base_ids.add(c["id"])
    c["rel_old"] = f"audio_ab/wave0_base/{c['id']}.wav"
    c["new"] = new_map.get(c["id"])
    clips.append(c)

# Include brand-new Wave clips (e.g. w1_rumble_pump_glue) that had no Wave 0 equivalent
for cid, nc in new_map.items():
    if cid not in base_ids:
        entry = dict(nc)
        entry["rel_old"] = nc["rel_wav"]
        entry["new"] = nc
        entry["only_new"] = True
        clips.append(entry)

payload = {
    "sample_rate": base_data["sample_rate"],
    "structs": base_data["structs"],
    "clips": clips,
}

HTML = r"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>bobOS V08 — Offline DSP A/B Audition Room</title>
<meta name="viewport" content="width=device-width, initial-scale=1">
<style>
  :root {
    --bg:#0c0e12; --card:#151922; --card2:#10131a; --line:#272e3c;
    --ink:#edf1f7; --dim:#8e99ad; --acc:#2dd4bf; --old:#f59e0b; --new:#4ade80;
    --bad:#f87171; --warn:#fbbf24; --blue:#60a5fa;
  }
  * { box-sizing:border-box; }
  body { margin:0; background:var(--bg); color:var(--ink); font:14px/1.45 -apple-system,BlinkMacSystemFont,"Segoe UI",Helvetica,Arial,sans-serif; }
  header { padding:22px 28px; border-bottom:1px solid var(--line); background:linear-gradient(180deg,#141a26,#0c0e12); }
  header h1 { margin:0 0 4px; font-size:22px; }
  header p { margin:0; color:var(--dim); font-size:13px; }
  .bar-top { position:sticky; top:0; z-index:10; background:#0c0e12f2; backdrop-filter:blur(8px);
             border-bottom:1px solid var(--line); padding:10px 28px; display:flex; gap:10px; flex-wrap:wrap; align-items:center; justify-content:space-between; }
  .tabs, .controls { display:flex; gap:8px; flex-wrap:wrap; align-items:center; }
  button { background:var(--card); color:var(--ink); border:1px solid var(--line); border-radius:8px;
           padding:6px 12px; cursor:pointer; font-size:13px; font-weight:600; }
  button:hover { border-color:#4b5770; }
  button.on { background:var(--ink); color:#000; border-color:var(--ink); }
  button.primary { background:var(--acc); color:#041512; border-color:var(--acc); }
  button.ab-a { border-color:var(--old); color:var(--old); }
  button.ab-a.active { background:var(--old); color:#140e02; }
  button.ab-b { border-color:var(--new); color:var(--new); }
  button.ab-b.active { background:var(--new); color:#04160b; }
  button.ab-b:disabled { opacity:.35; cursor:not-allowed; }
  main { max-width:1240px; margin:0 auto; padding:20px 28px 64px; }
  .summary { display:grid; grid-template-columns:repeat(auto-fit,minmax(210px,1fr)); gap:12px; margin-bottom:20px; }
  .stat { background:var(--card); border:1px solid var(--line); border-radius:10px; padding:12px 14px; }
  .stat b { display:block; font-size:20px; margin-bottom:2px; }
  .stat span { color:var(--dim); font-size:12px; }
  .callout { background:var(--card); border:1px solid var(--line); border-left:4px solid var(--acc);
             border-radius:10px; padding:12px 14px; margin-bottom:20px; font-size:13px; }
  .callout.warn { border-left-color:var(--warn); }
  .grid { display:grid; grid-template-columns:repeat(auto-fit,minmax(520px,1fr)); gap:14px; }
  .card { background:var(--card); border:1px solid var(--line); border-radius:12px; padding:14px 16px; display:flex; flex-direction:column; gap:10px; }
  .card.hide { display:none; }
  .card-hd { display:flex; justify-content:space-between; align-items:flex-start; gap:10px; }
  .card-hd h3 { margin:0; font-size:15px; }
  .card-hd .sub { color:var(--dim); font-size:12px; margin-top:2px; }
  .badge { font-size:11px; padding:2px 8px; border-radius:99px; border:1px solid var(--line); color:var(--dim); white-space:nowrap; }
  .badge.ok { color:var(--new); border-color:#22543d; background:#0d2318; }
  .badge.bad { color:var(--bad); border-color:#7f1d1d; background:#261013; }
  .badge.warn { color:var(--warn); border-color:#78350f; background:#261b0b; }
  .player-row { display:flex; gap:8px; align-items:center; flex-wrap:wrap; background:var(--card2); border:1px solid var(--line); border-radius:9px; padding:8px 10px; }
  .seek { flex:1; min-width:140px; accent-color:var(--acc); }
  .time { font:12px ui-monospace,SFMono-Regular,Menlo,monospace; color:var(--dim); min-width:74px; text-align:right; }
  .metrics { display:grid; grid-template-columns:repeat(5,1fr); gap:6px; }
  .m { background:var(--card2); border:1px solid var(--line); border-radius:7px; padding:6px 8px; }
  .m small { display:block; color:var(--dim); font-size:10px; text-transform:uppercase; letter-spacing:.04em; }
  .m b { font:13px ui-monospace,SFMono-Regular,Menlo,monospace; }
  .m b.bad { color:var(--bad); } .m b.warn { color:var(--warn); } .m b.ok { color:var(--new); }
  .vote-row { display:flex; gap:8px; align-items:center; flex-wrap:wrap; }
  .vote-row input { flex:1; min-width:180px; background:var(--card2); color:var(--ink); border:1px solid var(--line); border-radius:7px; padding:6px 9px; font-size:12px; }
  .vbtn { font-size:12px; padding:4px 10px; }
  .vbtn.pass.on { background:var(--new); color:#04160b; border-color:var(--new); }
  .vbtn.fix.on { background:var(--bad); color:#1a0505; border-color:var(--bad); }
  .modal { position:fixed; inset:0; background:#000a; display:none; align-items:center; justify-content:center; z-index:99; }
  .modal.open { display:flex; }
  .modal-box { background:var(--card); border:1px solid var(--line); border-radius:12px; padding:18px; width:min(760px,92vw); }
  textarea { width:100%; height:260px; background:var(--card2); color:var(--ink); border:1px solid var(--line); border-radius:8px; padding:10px; font:12px ui-monospace,Menlo,monospace; }
</style>
</head>
<body>
<header>
  <h1>bobOS V08 — Offline DSP A/B Audition Room (Wave 0 Baseline Live)</h1>
  <p>Studio headphone/monitor audition rendered directly from C99 <code>core/*.c</code> @ 44,118 Hz · Instant mid-loop A (OLD 0424647) vs B (NEW Wave) switching · Zero FM-1 flashing needed until approved</p>
</header>

<div class="bar-top">
  <div class="tabs" id="waveTabs">
    <button data-w="all" class="on">All Waves</button>
    <button data-w="Wave 1">Wave 1 · Master Bus</button>
    <button data-w="Wave 2">Wave 2 · Drums + Sampler</button>
    <button data-w="Wave 3">Wave 3 · ACID + MONO</button>
    <button data-w="Wave 4">Wave 4 · VA-POLY + CHORD + FM</button>
    <button data-w="Wave 5">Wave 5 · WAVE + MODAL</button>
  </div>
  <div class="controls">
    <button id="btnLoop" class="on">Loop: ON</button>
    <button id="btnMatch" class="on">RMS Match: ON</button>
    <button id="btnStopAll">Stop All</button>
    <button id="btnExport" class="primary">Copy Feedback Report</button>
  </div>
</div>

<main>
  <div class="summary" id="summaryCards"></div>
  <div class="callout warn" id="auditFindings"></div>
  <div class="grid" id="clipGrid"></div>
</main>

<div class="modal" id="exportModal">
  <div class="modal-box">
    <h3 style="margin:0 0 8px">A/B Audition Feedback Report</h3>
    <textarea id="exportText" readonly></textarea>
    <div style="display:flex;gap:8px;justify-content:flex-end;margin-top:10px">
      <button id="btnCopyNow" class="primary">Copy to Clipboard</button>
      <button id="btnCloseModal">Close</button>
    </div>
  </div>
</div>

<script>
const DATA = __PAYLOAD_JSON__;

(function () {
  var LS_KEY = 'bobos_v08_ab_feedback_v1';
  var state = {};
  try { state = JSON.parse(localStorage.getItem(LS_KEY) || '{}'); } catch (e) { state = {}; }
  function saveState() { try { localStorage.setItem(LS_KEY, JSON.stringify(state)); } catch (e) {} }

  var loopOn = true;
  var rmsMatch = true;
  var curWave = 'all';
  var players = {}; // id -> { a, b, mode:'A'|'B', playing, seek, timeEl, btnPlay, btnA, btnB }

  function stopAll(exceptId) {
    Object.keys(players).forEach(function (id) {
      if (id === exceptId) return;
      var p = players[id];
      p.a.pause(); if (p.b) p.b.pause();
      p.playing = false;
      p.btnPlay.textContent = 'Play';
    });
  }

  function applyGain(p, clip) {
    // Match louder clip down to quieter RMS so louder never fools the ear
    if (!rmsMatch || !clip.new || !p.b) {
      p.a.volume = 1.0;
      if (p.b) p.b.volume = 1.0;
      return;
    }
    var rmsA = 0.5 * (clip.rms_l_db + clip.rms_r_db);
    var rmsB = 0.5 * (clip.new.rms_l_db + clip.new.rms_r_db);
    var diff = rmsB - rmsA; // positive => B louder
    if (diff > 0) {
      p.a.volume = 1.0;
      p.b.volume = Math.max(0.1, Math.min(1.0, Math.pow(10, -diff / 20)));
    } else {
      p.b.volume = 1.0;
      p.a.volume = Math.max(0.1, Math.min(1.0, Math.pow(10, diff / 20)));
    }
  }

  function renderSummary() {
    var s = DATA.structs;
    var readyNew = DATA.clips.filter(function (c) { return !!c.new; }).length;
    var maxSpread = 0;
    var minPk = 0, maxPk = -99;
    var badLR = [];
    DATA.clips.forEach(function (c) {
      var pk = Math.max(c.peak_l_db, c.peak_r_db);
      if (pk > maxPk) maxPk = pk;
      if (pk < minPk) minPk = pk;
      if (Math.abs(c.lr_diff_db) >= 0.35 || Math.abs(c.peak_l_db - c.peak_r_db) >= 0.8) {
        badLR.push(c.id + ' (L-R ' + (c.lr_diff_db >= 0 ? '+' : '') + c.lr_diff_db.toFixed(2) + ' dB)');
      }
    });
    maxSpread = maxPk - minPk;
    document.getElementById('summaryCards').innerHTML =
      '<div class="stat"><b>' + DATA.clips.length + ' Clips</b><span>' + readyNew + ' have NEW Wave B renders · ' + (DATA.clips.length - readyNew) + ' awaiting Waves 1-5</span></div>' +
      '<div class="stat"><b>' + s.Voice + ' B / voice</b><span>16 voices = ' + s.Voice_x16 + ' B (+4.6 KB leaner than 8 KB estimate!)</span></div>' +
      '<div class="stat"><b style="color:var(--bad)">' + maxSpread.toFixed(1) + ' dB</b><span>Baseline gain spread (-27.0 dB 303 vs -8.4 dB FM E.Piano)</span></div>' +
      '<div class="stat"><b style="color:var(--warn)">' + badLR.length + ' Stereo Skews</b><span>Baseline clips with L/R imbalance caught by Wave 0</span></div>';

    document.getElementById('auditFindings').innerHTML =
      '<b>Wave 0 Baseline Findings (0424647 measured @ ' + DATA.sample_rate + ' Hz):</b> ' +
      '1) <b>Massive 18.6 dB gain mismatch</b> across engines (<code>ACID 303</code> sits at <b>-27.0 dBFS</b> while <code>FM E.Piano</code> hits <b>-8.4 dBFS</b> and <code>VA-Poly Pad</code> hits <b>-10.2 dBFS</b> — explaining why cranking volume to hear the 303 clips chords/pads on the headphone amp). ' +
      '2) <b>Stereo pull confirmed:</b> ' + (badLR.length ? badLR.join(', ') : 'none') + ' (root cause: <code>POLY_SPREAD[0] = -0.18f</code> pans Note 1 left instead of 0.0 center, plus Juno chorus tap asymmetry). ' +
      '3) <b>Bonus SRAM headroom:</b> <code>sizeof(Voice)</code> is <b>' + s.Voice + ' B</b> (3.3 KB total for 16 voices, well under the 8 KB budget).';
  }

  function clsLR(v) { var a = Math.abs(v); return a >= 0.5 ? 'bad' : (a >= 0.2 ? 'warn' : 'ok'); }
  function clsPk(v) { return v > -1.0 ? 'bad' : (v < -22.0 ? 'warn' : 'ok'); }

  function renderCards() {
    var grid = document.getElementById('clipGrid');
    grid.innerHTML = '';
    DATA.clips.forEach(function (c) {
      var st = state[c.id] || { vote: '', note: '' };
      var el = document.createElement('div');
      el.className = 'card' + (curWave !== 'all' && c.wave !== curWave ? ' hide' : '');
      el.setAttribute('data-w', c.wave);

      var hasNew = !!c.new;
      var activeM = hasNew ? c.new : c;
      var lrFail = hasNew && Math.abs(activeM.lr_diff_db) > 0.5;
      var badgeCls = lrFail ? 'bad' : (hasNew ? 'ok' : (Math.abs(c.lr_diff_db) >= 0.5 || Math.max(c.peak_l_db, c.peak_r_db) < -22 ? 'warn' : ''));
      var badgeTxt = lrFail ? ('FAIL L/R > 0.5 dB') : (hasNew ? (c.wave + ' · A/B READY') : (c.wave + ' · BASELINE ONLY'));
      var pkMax = Math.max(activeM.peak_l_db, activeM.peak_r_db);
      var pkLRDiff = activeM.peak_l_db - activeM.peak_r_db;

      el.innerHTML =
        '<div class="card-hd">' +
          '<div><h3>' + c.title + '</h3><div class="sub">' + c.engine + ' · ' + c.desc + '</div></div>' +
          '<span class="badge ' + badgeCls + '">' + badgeTxt + '</span>' +
        '</div>' +
        '<div class="player-row">' +
          '<button class="btn-play">Play</button>' +
          (c.only_new ? '' : '<button class="ab-a' + (hasNew ? '' : ' active') + '">A · OLD (0424647)</button>') +
          '<button class="ab-b' + (hasNew ? ' active' : '') + '"' + (hasNew ? '' : ' disabled') + '>B · NEW' + (hasNew ? ' (' + c.new.batch + ')' : ' (pending)') + '</button>' +
          '<input class="seek" type="range" min="0" max="1000" value="0">' +
          '<span class="time">0.0s / ' + activeM.dur_s.toFixed(1) + 's</span>' +
        '</div>' +
        '<div class="metrics">' +
          '<div class="m"><small>Peak L / R</small><b class="' + clsPk(pkMax) + '">' + activeM.peak_l_db.toFixed(1) + ' / ' + activeM.peak_r_db.toFixed(1) + '</b></div>' +
          '<div class="m"><small>RMS L / R</small><b>' + activeM.rms_l_db.toFixed(1) + ' / ' + activeM.rms_r_db.toFixed(1) + '</b></div>' +
          '<div class="m"><small>L-R RMS (<=0.5)</small><b class="' + clsLR(activeM.lr_diff_db) + '">' + (activeM.lr_diff_db >= 0 ? '+' : '') + activeM.lr_diff_db.toFixed(2) + ' dB</b></div>' +
          '<div class="m"><small>L-R Peak</small><b class="' + clsLR(pkLRDiff) + '">' + (pkLRDiff >= 0 ? '+' : '') + pkLRDiff.toFixed(2) + ' dB</b></div>' +
          '<div class="m"><small>Corr / Clip</small><b class="' + ((activeM.clips_l + activeM.clips_r) > 0 ? 'bad' : 'ok') + '">' + activeM.corr.toFixed(2) + ' / ' + (activeM.clips_l + activeM.clips_r) + '</b></div>' +
        '</div>' +
        '<div class="vote-row">' +
          '<button class="vbtn pass' + (st.vote === 'PASS' ? ' on' : '') + '">Approve</button>' +
          '<button class="vbtn fix' + (st.vote === 'FIX' ? ' on' : '') + '">Needs Work</button>' +
          '<input type="text" placeholder="Listening notes (tone, punch, balance, stereo...)" value="' + (st.note || '').replace(/"/g, '&quot;') + '">' +
        '</div>';

      var a = new Audio(c.rel_old);
      a.loop = loopOn;
      var b = hasNew ? new Audio(c.new.rel_wav) : null;
      if (b) b.loop = loopOn;

      var p = {
        a: a, b: b, mode: hasNew ? 'B' : 'A', playing: false, clip: c,
        btnPlay: el.querySelector('.btn-play'),
        btnA: el.querySelector('.ab-a'),
        btnB: el.querySelector('.ab-b'),
        seek: el.querySelector('.seek'),
        timeEl: el.querySelector('.time')
      };
      players[c.id] = p;
      applyGain(p, c);

      function activeAudio() { return (p.mode === 'B' && p.b) ? p.b : p.a; }
      function syncSwitch(newMode) {
        if (newMode === 'B' && !p.b) return;
        var prev = activeAudio();
        var t = prev.currentTime;
        var wasPlaying = p.playing;
        p.a.pause(); if (p.b) p.b.pause();
        p.mode = newMode;
        if (p.btnA) p.btnA.classList.toggle('active', newMode === 'A');
        p.btnB.classList.toggle('active', newMode === 'B');
        var next = activeAudio();
        try { next.currentTime = Math.min(t, isFinite(next.duration) ? next.duration : t); } catch (e) {}
        if (wasPlaying) next.play();
      }

      p.btnPlay.addEventListener('click', function () {
        var cur = activeAudio();
        if (p.playing) {
          cur.pause(); p.playing = false; p.btnPlay.textContent = 'Play';
        } else {
          stopAll(c.id);
          applyGain(p, c);
          cur.play(); p.playing = true; p.btnPlay.textContent = 'Pause';
        }
      });
      if (p.btnA) p.btnA.addEventListener('click', function () { syncSwitch('A'); });
      p.btnB.addEventListener('click', function () { syncSwitch('B'); });
      p.seek.addEventListener('input', function () {
        var cur = activeAudio();
        var d = isFinite(cur.duration) && cur.duration > 0 ? cur.duration : c.dur_s;
        cur.currentTime = (Number(p.seek.value) / 1000) * d;
      });
      function onTime() {
        var cur = activeAudio();
        var d = isFinite(cur.duration) && cur.duration > 0 ? cur.duration : c.dur_s;
        p.seek.value = Math.round((cur.currentTime / d) * 1000);
        p.timeEl.textContent = cur.currentTime.toFixed(1) + 's / ' + d.toFixed(1) + 's';
      }
      a.addEventListener('timeupdate', onTime);
      a.addEventListener('ended', function () { if (!loopOn) { p.playing = false; p.btnPlay.textContent = 'Play'; } });
      if (b) {
        b.addEventListener('timeupdate', onTime);
        b.addEventListener('ended', function () { if (!loopOn) { p.playing = false; p.btnPlay.textContent = 'Play'; } });
      }

      var btnPass = el.querySelector('.vbtn.pass');
      var btnFix = el.querySelector('.vbtn.fix');
      var noteIn = el.querySelector('.vote-row input');
      btnPass.addEventListener('click', function () {
        state[c.id] = state[c.id] || {};
        state[c.id].vote = state[c.id].vote === 'PASS' ? '' : 'PASS';
        btnPass.classList.toggle('on', state[c.id].vote === 'PASS');
        btnFix.classList.remove('on');
        saveState();
      });
      btnFix.addEventListener('click', function () {
        state[c.id] = state[c.id] || {};
        state[c.id].vote = state[c.id].vote === 'FIX' ? '' : 'FIX';
        btnFix.classList.toggle('on', state[c.id].vote === 'FIX');
        btnPass.classList.remove('on');
        saveState();
      });
      noteIn.addEventListener('input', function () {
        state[c.id] = state[c.id] || {};
        state[c.id].note = noteIn.value;
        saveState();
      });

      grid.appendChild(el);
    });
  }

  document.querySelectorAll('#waveTabs button').forEach(function (btn) {
    btn.addEventListener('click', function () {
      curWave = btn.getAttribute('data-w');
      document.querySelectorAll('#waveTabs button').forEach(function (b) { b.classList.toggle('on', b === btn); });
      document.querySelectorAll('#clipGrid .card').forEach(function (card) {
        var w = card.getAttribute('data-w');
        card.classList.toggle('hide', curWave !== 'all' && w !== curWave);
      });
    });
  });

  document.getElementById('btnLoop').addEventListener('click', function () {
    loopOn = !loopOn;
    this.classList.toggle('on', loopOn);
    this.textContent = 'Loop: ' + (loopOn ? 'ON' : 'OFF');
    Object.keys(players).forEach(function (id) {
      players[id].a.loop = loopOn;
      if (players[id].b) players[id].b.loop = loopOn;
    });
  });
  document.getElementById('btnMatch').addEventListener('click', function () {
    rmsMatch = !rmsMatch;
    this.classList.toggle('on', rmsMatch);
    this.textContent = 'RMS Match: ' + (rmsMatch ? 'ON' : 'OFF');
    Object.keys(players).forEach(function (id) { applyGain(players[id], players[id].clip); });
  });
  document.getElementById('btnStopAll').addEventListener('click', function () { stopAll(null); });

  document.getElementById('btnExport').addEventListener('click', function () {
    var lines = ['bobOS V08 — Offline DSP A/B Feedback Report', ''];
    DATA.clips.forEach(function (c) {
      var st = state[c.id] || {};
      if (st.vote || st.note) {
        lines.push('[' + (st.vote || 'NOTE') + '] ' + c.wave + ' · ' + c.title + ' (' + c.id + ')' + (st.note ? ' — ' + st.note : ''));
      }
    });
    if (lines.length === 2) lines.push('(No votes or notes recorded yet.)');
    document.getElementById('exportText').value = lines.join('\n');
    document.getElementById('exportModal').classList.add('open');
  });
  document.getElementById('btnCloseModal').addEventListener('click', function () {
    document.getElementById('exportModal').classList.remove('open');
  });
  document.getElementById('btnCopyNow').addEventListener('click', function () {
    var ta = document.getElementById('exportText');
    ta.select();
    if (navigator.clipboard) navigator.clipboard.writeText(ta.value);
    else document.execCommand('copy');
    this.textContent = 'Copied!';
    var self = this;
    setTimeout(function () { self.textContent = 'Copy to Clipboard'; }, 1200);
  });

  renderSummary();
  renderCards();
})();
</script>
</body>
</html>
"""

out = HTML.replace("__PAYLOAD_JSON__", json.dumps(payload))
with open(OUT_HTML, "w") as f:
    f.write(out)
print("Wrote", OUT_HTML, f"({len(out)} bytes, {len(clips)} clips)")
