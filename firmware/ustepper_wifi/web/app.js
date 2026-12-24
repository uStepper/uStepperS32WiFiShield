(() => {
  'use strict';
  const $ = (id) => document.getElementById(id);
  const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));
  const num = (v, d = 2) => (Number.isFinite(Number(v)) ? Number(v).toFixed(d) : '—');
  const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
  const fmtDuration = (ms) => {
    const s = Math.max(0, Math.round((ms || 0) / 1000));
    return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}`;
  };

  const S = {
    token: sessionStorage.getItem('us_token') || '',
    info: null,
    status: null,
    ws: null,
    wsOpen: false,
    reconnectTimer: null,
    jobs: [],
    selectedJobId: null,
    selectedJob: null,
    stream: null,
    draggingTarget: false,
    pendingMode: null,
    pendingModeUntil: 0,
    tuningLoaded: false,
    settingsLoaded: false,
    inputsBuiltFor: '',
    lastMode: '',
    targetDirty: false,
    otaBusy: false,
    setupPoll: null,
  };

  // ---------------------------------------------------------------------
  // API / auth
  // ---------------------------------------------------------------------
  async function rawApi(path, opts = {}, auth = true) {
    const headers = Object.assign({}, opts.headers || {});
    if (auth && S.token) headers['X-Auth'] = S.token;
    if (opts.body && typeof opts.body === 'string' && !headers['Content-Type']) headers['Content-Type'] = 'application/json';
    const res = await fetch(path, { ...opts, headers, cache: 'no-store' });
    let data = null;
    try { data = await res.json(); } catch (_) {}
    if (!res.ok) {
      const err = new Error((data && data.error) || `Request failed (${res.status})`);
      err.status = res.status;
      throw err;
    }
    return data || {};
  }

  async function api(path, body, method = 'POST') {
    try {
      return await rawApi(path, { method, body: body === undefined ? undefined : JSON.stringify(body) });
    } catch (e) {
      if (e.status === 401) showLogin();
      throw e;
    }
  }

  function toast(message, type = '', timeout = 4500) {
    const el = document.createElement('div');
    el.className = `toast ${type}`;
    el.textContent = message;
    $('toastStack').appendChild(el);
    setTimeout(() => { el.style.opacity = '0'; setTimeout(() => el.remove(), 250); }, timeout);
  }

  async function run(fn, okMessage = '') {
    try {
      const r = await fn();
      if (okMessage) toast(okMessage, 'ok');
      return r;
    } catch (e) {
      toast(e.message || 'Something went wrong', 'err', 6000);
      return null;
    }
  }

  // ---------------------------------------------------------------------
  // Entry / gate
  // ---------------------------------------------------------------------
  function hideGate() { $('gate').classList.add('hidden'); $('main').classList.remove('hidden'); }
  function showGate() { $('gate').classList.remove('hidden'); $('main').classList.add('hidden'); disconnectWs(); }

  function showSetup(info) {
    showGate();
    S.info = info;
    $('setupView').classList.remove('hidden');
    $('loginView').classList.add('hidden');
    $('setupForm').classList.remove('hidden');
    $('setupDone').classList.add('hidden');
    $('setupApName').textContent = info.apSsid || 'uStepper-XXXXXX';
  }

  function showLogin() {
    showGate();
    $('setupView').classList.add('hidden');
    $('loginView').classList.remove('hidden');
  }

  async function boot() {
    try {
      const info = await rawApi('/api/info', {}, false);
      S.info = info;
      $('loginTitle').textContent = `Connect to ${info.name || 'your motor'}.`;
      $('loginDevice').textContent = info.name || 'this shield';
      $('loginAp').textContent = info.apSsid || 'uStepper-XXXXXX';
      if (info.needsSetup) { showSetup(info); return; }
      if (S.token) {
        try {
          const status = await rawApi('/api/status');
          enterApp(status);
          return;
        } catch (e) {
          if (e.status !== 401) console.warn(e);
        }
      }
      showLogin();
    } catch (e) {
      setTimeout(boot, 1500);
    }
  }

  function enterApp(status) {
    hideGate();
    applyStatus(status);
    connectWs();
    loadJobs();
  }

  $('setupForm').addEventListener('submit', async (e) => {
    e.preventDefault();
    const err = $('setupError');
    err.classList.add('hidden');
    const pw = $('setupPassword').value;
    if (pw !== $('setupPassword2').value) {
      err.textContent = 'The passwords do not match.';
      err.classList.remove('hidden');
      return;
    }
    try {
      const res = await rawApi('/api/setup', {
        method: 'POST',
        body: JSON.stringify({
          name: $('setupName').value.trim() || 'uStepper motor',
          password: pw,
          wifiSsid: $('setupWifiSsid').value.trim(),
          wifiPass: $('setupWifiPass').value,
        }),
      }, false);
      S.token = res.token;
      sessionStorage.setItem('us_token', res.token);
      $('doneApName').textContent = res.apSsid || S.info.apSsid;
      $('setupForm').classList.add('hidden');
      $('setupDone').classList.remove('hidden');
      // Once the user joins the newly protected hotspot, this page resumes.
      clearInterval(S.setupPoll);
      S.setupPoll = setInterval(async () => {
        try {
          const info = await rawApi('/api/info', {}, false);
          if (info.configured && S.token) {
            const status = await rawApi('/api/status');
            clearInterval(S.setupPoll);
            enterApp(status);
            loadJobs();
          }
        } catch (_) {}
      }, 1800);
    } catch (ex) {
      err.textContent = ex.message;
      err.classList.remove('hidden');
    }
  });

  $('loginForm').addEventListener('submit', async (e) => {
    e.preventDefault();
    const err = $('loginError');
    err.classList.add('hidden');
    try {
      const res = await rawApi('/api/login', { method: 'POST', body: JSON.stringify({ password: $('loginPassword').value }) }, false);
      S.token = res.token;
      sessionStorage.setItem('us_token', res.token);
      $('loginPassword').value = '';
      const status = await rawApi('/api/status');
      enterApp(status);
      loadJobs();
    } catch (ex) {
      err.textContent = ex.message;
      err.classList.remove('hidden');
    }
  });

  // ---------------------------------------------------------------------
  // WebSocket / status
  // ---------------------------------------------------------------------
  function disconnectWs() {
    clearTimeout(S.reconnectTimer);
    if (S.ws) { try { S.ws.onclose = null; S.ws.close(); } catch (_) {} S.ws = null; }
    S.wsOpen = false;
  }

  function connectWs() {
    if (!S.token) return;
    disconnectWs();
    const proto = location.protocol === 'https:' ? 'wss' : 'ws';
    const url = `${proto}://${location.hostname}:81/ws?token=${encodeURIComponent(S.token)}`;
    let ws;
    try { ws = new WebSocket(url); } catch (_) { S.reconnectTimer = setTimeout(connectWs, 1600); return; }
    S.ws = ws;
    ws.onopen = () => { S.wsOpen = true; };
    ws.onmessage = (ev) => {
      let msg;
      try { msg = JSON.parse(ev.data); } catch (_) { return; }
      if (msg.type === 'error') {
        const text = msg.message || 'Command refused';
        if (/Stopped by (RS485 master|hold input)/i.test(text)) {
          // The S32/gateway ended our live control; stop sending until the
          // operator presses a control again.
          S.draggingTarget = false;
          stopStream(false);
        }
        toast(text, 'err', 6000);
        return;
      }
      if (msg.motion) applyStatus(msg);
    };
    ws.onclose = () => {
      if (S.ws !== ws) return;
      S.wsOpen = false; S.ws = null;
      S.reconnectTimer = setTimeout(connectWs, 1500);
    };
    ws.onerror = () => {};
  }

  function modeFromStatus(m) {
    if (m.loopMode === 3) return 'force';
    if (m.loopMode === 2) return 'spring';
    if (m.opMode === 1) return 'speed';
    return 'hold';
  }

  function computeStateLabel(s) {
    const m = s.motion;
    if (!s.info.configured) return ['Setup', 'warn'];
    if (!s.link.ok) return ['S32 offline', 'bad'];
    if (m.torqueCapable && !m.torqueReady) return ['Calibration needed', 'bad'];
    if (s.playback.active) return [s.playback.paused ? 'Replay paused' : 'Replaying', s.playback.paused ? 'warn' : 'ok'];
    if (s.recording.active) return ['Recording', 'warn'];
    if (m.stream.active) return [m.stream.control === 1 ? 'Following target' : m.stream.control === 2 ? 'Turning' : 'Applying force', 'ok'];
    if (m.moving) return ['Moving', 'ok'];
    if (m.loopMode === 3) return ['Force ready', 'ok'];
    if (m.loopMode === 2) return ['Holding softly', 'ok'];
    if (m.brakeMode === 0 && m.loopMode !== 2) return ['Free', ''];
    return ['Holding position', 'ok'];
  }

  function calFaultText(code) {
    switch (Number(code)) {
      case 0: return '';
      case 1: return 'The encoder could not be read during torque calibration.';
      case 2: return 'The calibration did not settle on opposite sides.';
      case 3: return 'The shaft did not move enough during calibration.';
      case 4: return 'The calibration movement was asymmetric.';
      default: return `Torque calibration failed (code ${code}).`;
    }
  }

  function renderBanners(s) {
    const b = [];
    if (!s.link.ok) {
      b.push(['err', '<b>No answer from the uStepper S32.</b> Check that the shield is seated, the S32 is powered, and its sketch uses Modbus RTU at 500 kbaud on Serial2 (D4/D5).']);
    } else if (s.motion.torqueCapable && !s.motion.torqueReady) {
      b.push(['err', `<b>Compliant control is unavailable.</b> ${esc(calFaultText(s.motion.calFault))} Clear the fault and keep the shaft free and still during reset.`]);
    }
    if (s.link.ok && !s.motion.trajectoryCapable) {
      b.push(['info', '<b>Basic S32 Modbus firmware detected.</b> Position, speed and standard compliant registers work. Live drag, buffered replay and inputs need the extended profile on the S32.']);
    }
    if (s.motion.owner === 'rs485' && !s.playback.active && !s.motion.stream.active) {
      b.push(['info', '<b>RS485 master is controlling motion.</b> Manual controls stay locked until it finishes or releases the bus.']);
    }
    if (s.playback.error) b.push(['err', `<b>Replay:</b> ${esc(s.playback.error)}`]);
    if (s.recording.error) b.push(['warn', `<b>Recording:</b> ${esc(s.recording.error)}`]);
    if (s.motion.torqueFault && s.link.ok) {
      b.push(['warn', `<b>Torque protection is latched</b> (bits 0x${Number(s.motion.torqueFault).toString(16)}). Remove the cause, then use Clear torque fault.`]);
    }
    if (!s.motion.gatesSatisfied && s.link.ok) {
      b.push(['warn', '<b>An input condition is open.</b> Replay is paused or refused until its trigger contact is closed.']);
    }
    $('bannerStack').innerHTML = b.map(([t, h]) => `<div class="banner ${t}">${h}</div>`).join('');
  }

  function applyStatus(s) {
    if (!s || !s.info) return;
    if (!s.info.configured) { location.reload(); return; }
    S.status = s;
    const m = s.motion;
    const net = s.network;

    // Header
    $('deviceName').textContent = s.info.name;
    document.title = `${s.info.name} · uStepper`;
    const lp = $('linkPill');
    lp.className = `pill ${s.link.ok ? 'pill-ok' : 'pill-bad'}`;
    lp.innerHTML = `<i class="dot"></i><span>${s.link.ok ? (s.link.v2 ? 'S32 connected · ext' : 'S32 connected · basic') : 'S32 offline'}</span>`;
    const [label, kind] = computeStateLabel(s);
    const sp = $('statePill');
    sp.className = `pill ${kind === 'ok' ? 'pill-ok' : kind === 'warn' ? 'pill-warn' : kind === 'bad' ? 'pill-bad' : 'pill-neutral'}`;
    sp.innerHTML = `<i class="dot"></i><span>${esc(label)}</span>`;

    // A latched S32 Hold input must stop the browser sending immediately, even
    // before the WebSocket error event arrives. Movement resumes only after a
    // fresh press once the contact is released.
    const holdActive = (s.motion.inputs || []).some((inp) => inp.enabled && inp.action === 1 && (inp.active || inp.stateRaw));
    if (holdActive) {
      if (S.stream || S.draggingTarget) {
        S.draggingTarget = false;
        stopStream(false);
        toast('A Hold input is active. Release the contact and press a control again.', 'warn', 5000);
      }
    } else if (!S.stream && S.draggingTarget) {
      S.draggingTarget = false;
    }

    renderBanners(s);
    renderControl(s);
    renderTeach(s);
    renderTriggersLive(s);
    renderTuning(s);
    renderSettings(s);
  }

  // ---------------------------------------------------------------------
  // Control page
  // ---------------------------------------------------------------------
  function renderControl(s) {
    const m = s.motion;
    const canMove = s.link.ok && s.info.configured;
    const torqueReady = m.torqueReady;
    const streamOk = m.streamCapable && canMove;
    let mode = modeFromStatus(m);
    if (S.pendingMode && Date.now() < S.pendingModeUntil) mode = S.pendingMode;

    $('positionValue').textContent = num(m.position, 2);
    $('positionHint').textContent = m.loopMode === 2 || m.loopMode === 3 ? 'Actual torque-frame position' : 'Actual shaft position';
    $('heroSpeed').innerHTML = `${num(m.velocityRpm, 1)} <small>RPM</small>`;
    $('heroMode').textContent = mode === 'hold' ? 'Hold position' : mode === 'spring' ? 'Spring to position' : mode === 'speed' ? 'Turn continuously' : 'Apply force';
    $('heroTorque').innerHTML = `${num(m.torque, 1)} <small>%</small>`;
    $('heroCurrent').innerHTML = `${num(m.current, 2)} <small>A</small>`;
    const ownerText = s.playback.active ? 'REPLAY' : m.owner === 'rs485' ? 'RS485 MASTER' : m.stream.active ? 'LIVE CONTROL' : 'LIVE';
    $('heroOwner').textContent = ownerText;

    const uiTarget = S.draggingTarget ? Number($('targetSlider').value) : (Math.abs(Number(m.targetAngle)) < 360 ? Number(m.targetAngle) : Number(m.position));
    const actualPct = clamp(((Number(m.position) + 180) / 360) * 100, 0, 100);
    const targetPct = clamp(((uiTarget + 180) / 360) * 100, 0, 100);
    $('actualMarker').style.left = `${actualPct}%`;
    $('targetMarker').style.left = `${targetPct}%`;

    // Mode buttons
    const holdNow = (m.inputs || []).some((inp) => inp.enabled && inp.action === 1 && (inp.active || inp.stateRaw));
    document.querySelectorAll('.mode-btn').forEach((btn) => {
      const selected = btn.dataset.mode === mode;
      btn.classList.toggle('active', selected);
      btn.setAttribute('aria-pressed', selected ? 'true' : 'false');
      const needsTorque = btn.dataset.mode === 'spring' || btn.dataset.mode === 'force';
      btn.disabled = !canMove || holdNow || (needsTorque && !torqueReady);
    });
    $('modeSpring').title = !m.torqueCapable ? 'Requires compliant S32 firmware' : !torqueReady ? 'Torque calibration is not ready' : '';
    $('modeForce').title = $('modeSpring').title;

    // Control sets
    $('posControls').classList.toggle('hidden', mode !== 'hold' && mode !== 'spring');
    $('speedControls').classList.toggle('hidden', mode !== 'speed');
    $('forceControls').classList.toggle('hidden', mode !== 'force');
    const titles = { hold: ['Hold position', 'Drag to set a target. Release keeps it; the motor moves there.'], spring: ['Spring to position', 'Drag a new target. The shaft follows softly and yields when pushed.'], speed: ['Turn continuously', 'Hold the handle or buttons to turn. Release stops and holds.'], force: ['Apply force', 'Hold the handle to push. Release returns to a holding position.'] };
    $('controlTitle').textContent = titles[mode][0];
    $('controlHint').textContent = titles[mode][1];

    // Stream capability gating
    const disabledMsg = !canMove ? 'Connect to the S32 to control the motor.' : !m.streamCapable ? 'Live drag needs the extended S32 profile. Use Move to target and the relative buttons.' : '';
    $('controlDisabled').textContent = disabledMsg;
    $('controlDisabled').classList.toggle('hidden', !disabledMsg);
    ['targetSlider', 'speedSlider', 'forceSlider', 'turnCcw', 'turnCw'].forEach((id) => { $(id).disabled = !streamOk || holdNow; });
    $('goBtn').disabled = !canMove || holdNow;
    document.querySelectorAll('[data-rel]').forEach((b) => { b.disabled = !canMove || holdNow; });

    // Initialize target fields when mode changes or first load
    if (S.lastMode !== mode) {
      S.lastMode = mode;
      S.targetDirty = false;
      const initial = clamp(Number(m.position), -180, 180);
      if (document.activeElement !== $('targetInput')) $('targetInput').value = initial.toFixed(1);
      if (!S.draggingTarget && !S.stream) $('targetSlider').value = initial;
    }
    if (!S.draggingTarget && !S.stream && document.activeElement !== $('targetInput') && !S.targetDirty) {
      const t = clamp(Number(m.targetAngle), -180, 180);
      if (Number.isFinite(t)) { $('targetSlider').value = t; $('targetInput').value = t.toFixed(1); }
    }
    if (!document.activeElement || document.activeElement.id !== 'speedSlider') {
      const max = Math.max(10, Math.round(m.maxVelocity || 500));
      $('speedSlider').min = -max; $('speedSlider').max = max;
      if (!S.stream || S.stream.control !== 2) $('speedSlider').value = clamp(Number($('speedInput').value) || 60, -max, max);
    }
    $('forceLimit').textContent = `${num(m.torqueLimit || 100, 0)}%`;
    if (document.activeElement !== $('forceSlider') && (!S.stream || S.stream.control !== 3)) {
      const maxTorque = Math.max(1, Math.min(100, Number(m.torqueLimit || 100)));
      $('forceSlider').min = -maxTorque; $('forceSlider').max = maxTorque;
      $('forceSlider').value = clamp(Number($('forceInput').value) || 10, -maxTorque, maxTorque);
    }

    // Spring feel
    const feelOk = canMove && torqueReady;
    document.querySelectorAll('#stiffnessSeg button').forEach((b) => {
      b.classList.toggle('active', Number(b.dataset.level) === Number(m.stiffness));
      b.disabled = !feelOk;
    });
    $('feelUnavailable').classList.toggle('hidden', feelOk);
    $('complianceSlider').disabled = !feelOk;
    if (document.activeElement !== $('complianceSlider')) {
      $('complianceSlider').value = m.complianceTorque;
      $('complianceOut').textContent = `${Math.round(m.complianceTorque)}%`;
    }
    $('stiffnessSeg').style.opacity = feelOk ? '1' : '.45';
    $('freeBtn').disabled = !canMove;

    // Quick actions
    $('zeroBtn').disabled = !canMove;
    $('clearFaultBtn').disabled = !canMove || !m.torqueCapable;
    $('outputsState').textContent = !m.torqueCapable ? 'Not available in this mode' : (m.outputsEnabled ? 'Enabled' : 'Released (freewheel)');
    $('outputsState').className = `state-badge ${m.torqueCapable ? (m.outputsEnabled ? 'ok' : 'warn') : ''}`;

    // Telemetry
    $('telError').textContent = `${num(m.targetError, 2)}°`;
    $('telDriver').textContent = `${num(m.driverRpm, 1)} rpm`;
    $('telEncoder').textContent = `${num(m.encoderRpm, 1)} rpm`;
    $('telCurrent').textContent = `${num(m.current, 2)} / ${num(m.fullScaleCurrent, 2)} A`;
    $('telYield').textContent = `${num(m.effectiveYieldBand, 2)}°`;
    $('telMaxSpeed').textContent = `${num(m.maxVelocity, 0)} rpm`;
    $('telMaxAccel').textContent = `${num(m.maxAcceleration, 1)} rev/s²`;
    $('telOverruns').textContent = String(m.overruns ?? 0);
  }

  // ---------------------------------------------------------------------
  // Live stream helpers
  // ---------------------------------------------------------------------
  function sendStream(control, value) {
    if (!S.ws || !S.wsOpen) return false;
    S.ws.send(JSON.stringify({ type: 'stream', control, value }));
    return true;
  }

  function stopStream(sendZero) {
    const cur = S.stream;
    if (!cur) return;
    clearInterval(cur.timer);
    S.stream = null;
    if (sendZero) {
      if (!sendStream(0, 0)) api('/api/stream', { control: 0, value: 0 }).catch(() => {});
    }
  }

  function startStream(control, valueGetter, sendZeroOnRelease) {
    const s = S.status;
    if (!s || !s.link.ok || !s.motion.streamCapable) {
      toast('Live control needs the extended S32 firmware and a connected motor.', 'err');
      return false;
    }
    stopStream(true);
    const st = { control, valueGetter, sendZeroOnRelease, timer: null };
    S.stream = st;
    const tick = () => {
      if (S.stream !== st) return;
      if (!sendStream(control, Number(valueGetter()))) return;
    };
    tick();
    st.timer = setInterval(tick, 50);
    return true;
  }

  function cancelAnyPointerStream() {
    if (!S.stream) return;
    const zero = S.stream.sendZeroOnRelease;
    stopStream(zero);
  }

  // Position slider
  const targetSlider = $('targetSlider');
  targetSlider.addEventListener('pointerdown', (e) => {
    if (e.button !== undefined && e.button !== 0) return;
    S.draggingTarget = true;
    S.targetDirty = true;
    targetSlider.setPointerCapture?.(e.pointerId);
    startStream(1, () => targetSlider.value, false);
  });
  targetSlider.addEventListener('input', () => {
    $('targetInput').value = Number(targetSlider.value).toFixed(1);
    S.targetDirty = true;
    if (!S.stream && S.draggingTarget) startStream(1, () => targetSlider.value, false);
  });
  const releaseTarget = () => {
    if (!S.draggingTarget) return;
    S.draggingTarget = false;
    stopStream(false); // S32 watchdog holds the last target smoothly
    setTimeout(() => { S.targetDirty = false; }, 500);
  };
  targetSlider.addEventListener('pointerup', releaseTarget);
  targetSlider.addEventListener('pointercancel', releaseTarget);
  targetSlider.addEventListener('lostpointercapture', releaseTarget);

  // Speed slider (hold-to-run)
  const speedSlider = $('speedSlider');
  const releaseSpeed = () => stopStream(true);
  speedSlider.addEventListener('pointerdown', (e) => {
    if (e.button !== undefined && e.button !== 0) return;
    speedSlider.setPointerCapture?.(e.pointerId);
    startStream(2, () => speedSlider.value, true);
  });
  speedSlider.addEventListener('input', () => { $('speedInput').value = speedSlider.value; });
  speedSlider.addEventListener('pointerup', releaseSpeed);
  speedSlider.addEventListener('pointercancel', releaseSpeed);
  speedSlider.addEventListener('lostpointercapture', releaseSpeed);

  // Force slider (hold-to-run)
  const forceSlider = $('forceSlider');
  const releaseForce = () => stopStream(true);
  forceSlider.addEventListener('pointerdown', (e) => {
    if (e.button !== undefined && e.button !== 0) return;
    forceSlider.setPointerCapture?.(e.pointerId);
    startStream(3, () => forceSlider.value, true);
  });
  forceSlider.addEventListener('input', () => { $('forceInput').value = forceSlider.value; });
  forceSlider.addEventListener('pointerup', releaseForce);
  forceSlider.addEventListener('pointercancel', releaseForce);
  forceSlider.addEventListener('lostpointercapture', releaseForce);

  // Jog buttons: hold to turn
  document.querySelectorAll('.hold-btn').forEach((btn) => {
    let active = false;
    const begin = (e) => {
      e.preventDefault();
      if (e.stopPropagation) e.stopPropagation();
      if (active) return;
      const m = S.status?.motion;
      if (!m || !m.streamCapable || !S.status.link.ok) { toast('Live jog needs the extended S32 firmware.', 'err'); return; }
      if ((m.inputs || []).some((inp) => inp.enabled && inp.action === 1 && (inp.active || inp.stateRaw))) {
        toast('A Hold input is active. Release the contact first.', 'warn');
        return;
      }
      const val = Math.abs(Number($('speedInput').value) || 60) * Number(btn.dataset.dir);
      active = true;
      if (e.pointerId !== undefined) btn.setPointerCapture?.(e.pointerId);
      startStream(2, () => val, true);
    };
    const end = () => { if (!active) return; active = false; if (S.stream && S.stream.control === 2) stopStream(true); };
    btn._resetHold = () => { active = false; };
    btn.addEventListener('pointerdown', begin);
    btn.addEventListener('pointerup', end);
    btn.addEventListener('pointercancel', end);
    btn.addEventListener('lostpointercapture', end);
    btn.addEventListener('keydown', (e) => {
      if ((e.key === ' ' || e.key === 'Enter') && !e.repeat) begin(e);
    });
    btn.addEventListener('keyup', (e) => {
      if (e.key === ' ' || e.key === 'Enter') { e.preventDefault(); e.stopPropagation(); end(); }
    });
    btn.addEventListener('blur', end);
  });

  function cancelAllHolds() {
    document.querySelectorAll('.hold-btn').forEach((b) => { if (b._resetHold) b._resetHold(); });
    if (S.draggingTarget) releaseTarget();
    if (S.stream) cancelAnyPointerStream();
  }
  window.addEventListener('blur', cancelAllHolds);
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) cancelAllHolds();
  });

  // Mode / action buttons
  document.querySelectorAll('.mode-btn').forEach((btn) => btn.addEventListener('click', async () => {
    const mode = btn.dataset.mode;
    stopStream(false);
    const res = await run(() => api('/api/control/mode', { mode }));
    if (res) {
      S.pendingMode = mode;
      S.pendingModeUntil = Date.now() + 1400;
      S.lastMode = mode;
      S.targetDirty = false;
      if (mode === 'hold' || mode === 'spring') {
        const p = clamp(Number(S.status?.motion.position || 0), -180, 180);
        $('targetSlider').value = p;
        $('targetInput').value = p.toFixed(1);
      }
    }
  }));

  $('freeBtn').addEventListener('click', () => { stopStream(false); run(() => api('/api/control/free'), 'Motor outputs released'); });
  $('stopBtn').addEventListener('click', stopEverything);
  async function stopEverything() {
    stopStream(false);
    S.draggingTarget = false;
    await run(() => api('/api/control/stop'), 'Holding position');
  }

  $('goBtn').addEventListener('click', async () => {
    const value = Number($('targetInput').value);
    if (!Number.isFinite(value)) { toast('Enter a valid target angle.', 'err'); return; }
    stopStream(false);
    S.targetDirty = false;
    const r = await run(() => api('/api/control/move', { value, relative: false }), 'Moving to target');
    if (r) { $('targetSlider').value = clamp(value, -180, 180); }
  });
  $('targetInput').addEventListener('input', () => { S.targetDirty = true; });
  $('targetMinus').addEventListener('click', () => stepTarget(-1));
  $('targetPlus').addEventListener('click', () => stepTarget(1));
  function stepTarget(d) {
    const v = clamp((Number($('targetInput').value) || 0) + d, -180, 180);
    $('targetInput').value = v.toFixed(1); $('targetSlider').value = v; S.targetDirty = true;
  }
  document.querySelectorAll('[data-rel]').forEach((b) => b.addEventListener('click', () => {
    stopStream(false);
    run(() => api('/api/control/move', { value: Number(b.dataset.rel), relative: true }), `Turning ${b.dataset.rel}°`);
  }));

  document.querySelectorAll('#stiffnessSeg button').forEach((b) => b.addEventListener('click', () => {
    run(() => api('/api/config', { stiffness: Number(b.dataset.level) }), 'Stiffness updated');
  }));
  const complianceSlider = $('complianceSlider');
  complianceSlider.addEventListener('input', () => { $('complianceOut').textContent = `${complianceSlider.value}%`; });
  complianceSlider.addEventListener('change', () => run(() => api('/api/config', { complianceTorque: Number(complianceSlider.value) }), 'Spring force updated'));

  $('zeroBtn').addEventListener('click', () => {
    if (!confirm('Make the current shaft position the new 0°?')) return;
    run(() => api('/api/control/zero'), 'Zero position set');
  });
  $('clearFaultBtn').addEventListener('click', () => run(() => api('/api/control/clear-fault'), 'Faults cleared'));

  document.addEventListener('keydown', (e) => {
    if ($('main').classList.contains('hidden')) return;
    // Escape is a Hold/Stop shortcut from anywhere, including while a control
    // has focus. Space acts as the shortcut only when focus is not on an
    // interactive control, so native keyboard activation remains intact.
    if (e.key === 'Escape') {
      e.preventDefault();
      stopEverything();
      return;
    }
    if (e.code !== 'Space') return;
    const el = document.activeElement;
    const tag = (el && el.tagName) || '';
    if (['INPUT', 'TEXTAREA', 'SELECT', 'BUTTON', 'A'].includes(tag) || (el && el.isContentEditable)) return;
    e.preventDefault();
    stopEverything();
  });

  // ---------------------------------------------------------------------
  // Record & replay
  // ---------------------------------------------------------------------
  function renderTeach(s) {
    const rec = s.recording;
    const pb = s.playback;
    const can = s.info.configured && s.link.ok;
    $('recBadge').textContent = rec.active ? 'Recording' : rec.overflow ? 'Full' : 'Idle';
    $('recBadge').className = `state-badge ${rec.active ? 'warn' : rec.overflow ? 'err' : ''}`;
    $('recCount').textContent = String(rec.count || 0);
    $('recDuration').textContent = fmtDuration((rec.count || 0) * 50);
    $('recordBtn').disabled = !can || rec.active || Boolean(rec.overflow && rec.count > 0);
    $('recordBtn').classList.toggle('recording', rec.active);
    $('recordBtnText').textContent = rec.active ? 'Recording…' : rec.count > 0 && rec.overflow ? 'Recording full' : 'Start recording';
    $('saveRecordBtn').disabled = !(rec.active || (rec.count > 0 && rec.overflow));
    $('recordName').disabled = false;

    const label = !pb.active ? 'Idle' : pb.paused ? 'Paused' : 'Playing';
    $('pbBadge').textContent = label;
    $('pbBadge').className = `state-badge ${pb.active ? (pb.paused ? 'warn' : 'ok') : ''}`;
    const total = Number(pb.total || 0), consumed = Number(pb.consumed || 0);
    const pct = total > 0 ? clamp((consumed / total) * 100, 0, 100) : 0;
    $('playProgress').style.width = `${pct}%`;
    $('playProgressText').textContent = `${Math.round(pct)}%`;
    $('playBtn').disabled = !can || pb.active || !S.selectedJobId || !s.motion.trajectoryCapable;
    $('pauseBtn').disabled = !pb.active;
    $('pauseBtn').textContent = pb.active && pb.paused ? 'Resume' : 'Pause';
    $('pausePlaybackBtn').disabled = !pb.active;
    $('playError').textContent = pb.error || '';
    $('playError').classList.toggle('hidden', !pb.error);
    if (!s.motion.trajectoryCapable) {
      $('playNote').textContent = 'Buffered replay needs the extended S32 firmware.';
    } else {
      $('playNote').textContent = 'Replay starts from the current shaft position and follows the recorded path as offsets, so it never jumps at the start. Replay runs in Spring mode when compliant control is ready.';
    }
  }

  $('recordBtn').addEventListener('click', () => run(() => api('/api/recording/start'), 'Recording started'));
  $('saveRecordBtn').addEventListener('click', async () => {
    const name = $('recordName').value.trim() || 'My motion';
    const res = await run(() => api('/api/recording/stop', { name }));
    if (res) {
      toast('Motion saved', 'ok');
      await loadJobs();
      if (res.id) selectJob(res.id);
    }
  });

  $('playBtn').addEventListener('click', () => {
    if (!S.selectedJobId) { toast('Select a motion first.', 'err'); return; }
    run(() => api('/api/playback/start', { id: S.selectedJobId, speed: Number($('playSpeed').value), repeat: $('playRepeat').checked }), 'Replay started');
  });
  $('pauseBtn').addEventListener('click', () => {
    const paused = Boolean(S.status?.playback?.paused);
    run(() => api(paused ? '/api/playback/resume' : '/api/playback/pause'));
  });
  $('pausePlaybackBtn').addEventListener('click', () => run(() => api('/api/playback/stop'), 'Replay stopped'));

  $('uploadJob').addEventListener('change', async (e) => {
    const file = e.target.files && e.target.files[0];
    e.target.value = '';
    if (!file) return;
    try {
      const text = await file.text();
      const res = await rawApi('/api/jobs/import', { method: 'POST', body: text, headers: { 'Content-Type': 'application/json' } });
      toast('Motion uploaded', 'ok');
      await loadJobs();
      if (res.id) selectJob(res.id);
    } catch (ex) {
      if (ex.status === 401) showLogin();
      toast(ex.message || 'Upload failed', 'err');
    }
  });

  async function loadJobs() {
    try {
      const data = await rawApi('/api/jobs');
      S.jobs = data.jobs || [];
      const last = S.status?.playback?.lastJobId;
      if (!S.selectedJobId || !S.jobs.some((j) => j.id === S.selectedJobId)) {
        S.selectedJobId = (last && S.jobs.some((j) => j.id === last)) ? last : (S.jobs[0]?.id || null);
      }
      renderJobs();
      if (S.selectedJobId) await loadSelectedJob();
      else { S.selectedJob = null; renderTimeline(); }
    } catch (e) { if (e.status !== 401) console.warn(e); }
  }

  function renderJobs() {
    const sel = $('playJobSelect');
    sel.innerHTML = S.jobs.length
      ? S.jobs.map((j) => `<option value="${j.id}">${esc(j.name)} · ${fmtDuration(j.durationMs)}</option>`).join('')
      : '<option value="">No saved motions</option>';
    if (S.selectedJobId) sel.value = S.selectedJobId;
    $('jobsEmpty').classList.toggle('hidden', S.jobs.length > 0);
    $('jobsList').innerHTML = S.jobs.map((j) => `
      <div class="job-row ${j.id === S.selectedJobId ? 'selected' : ''}" data-id="${j.id}">
        <div class="job-main"><b>${esc(j.name)}</b><span>${fmtDuration(j.durationMs)} · ${j.sampleCount} samples · 20 Hz</span></div>
        <div class="job-actions">
          <button class="btn btn-quiet btn-small" data-act="select">Preview</button>
          <button class="btn btn-outline btn-small" data-act="download">Download</button>
          <button class="btn btn-quiet btn-small" data-act="delete">Delete</button>
        </div>
      </div>`).join('');
    $('jobsList').querySelectorAll('.job-row').forEach((row) => {
      const id = row.dataset.id;
      row.querySelectorAll('button').forEach((btn) => btn.addEventListener('click', async () => {
        const act = btn.dataset.act;
        if (act === 'select') selectJob(id);
        else if (act === 'download') downloadJob(id);
        else if (act === 'delete') {
          const job = S.jobs.find((j) => j.id === id);
          if (!confirm(`Delete "${job ? job.name : 'this motion'}"?`)) return;
          const res = await run(() => api('/api/jobs/delete', { id }));
          if (res) {
            if (S.selectedJobId === id) S.selectedJobId = null;
            await loadJobs();
          }
        }
      }));
    });
  }

  async function selectJob(id) {
    S.selectedJobId = id;
    $('playJobSelect').value = id;
    renderJobs();
    await loadSelectedJob();
  }

  async function loadSelectedJob() {
    if (!S.selectedJobId) { S.selectedJob = null; renderTimeline(); return; }
    try {
      S.selectedJob = await rawApi(`/api/jobs/get?id=${encodeURIComponent(S.selectedJobId)}`);
    } catch (_) { S.selectedJob = null; }
    renderTimeline();
  }

  async function downloadJob(id) {
    try {
      const res = await fetch(`/api/jobs/download?id=${encodeURIComponent(id)}`, { headers: { 'X-Auth': S.token } });
      if (!res.ok) throw new Error('Download failed');
      const blob = await res.blob();
      const job = S.jobs.find((j) => j.id === id);
      const a = document.createElement('a');
      a.href = URL.createObjectURL(blob);
      a.download = `${(job?.name || 'motion').replace(/[^\w\-]+/g, '_')}.json`;
      document.body.appendChild(a); a.click(); a.remove();
      setTimeout(() => URL.revokeObjectURL(a.href), 4000);
    } catch (e) { toast(e.message, 'err'); }
  }

  $('playJobSelect').addEventListener('change', () => { if ($('playJobSelect').value) selectJob($('playJobSelect').value); });

  function renderTimeline() {
    const job = S.selectedJob;
    const svg = $('timelineSvg');
    if (!job || !Array.isArray(job.samples) || job.samples.length === 0) {
      $('timelineTitle').textContent = 'Select a motion';
      $('timelineMeta').textContent = '—';
      svg.innerHTML = '<line x1="20" y1="150" x2="780" y2="150" stroke="rgba(11,11,12,.15)"/><text x="400" y="92" text-anchor="middle" font-family="Plex Mono, monospace" font-size="13" fill="#808080">No recording selected</text>';
      return;
    }
    const data = job.samples;
    const W = 800, H = 180, padX = 22, padY = 22;
    const t0 = data[0][0], t1 = data[data.length - 1][0] || 1;
    let min = Infinity, max = -Infinity;
    for (const p of data) { const v = Number(p[1]); if (v < min) min = v; if (v > max) max = v; }
    if (!Number.isFinite(min) || !Number.isFinite(max)) { min = 0; max = 0; }
    if (max - min < 0.5) { const c = (max + min) / 2; min = c - 0.5; max = c + 0.5; }
    const span = max - min;
    min -= span * 0.12; max += span * 0.12;
    const x = (t) => padX + ((t - t0) / Math.max(1, t1 - t0)) * (W - padX * 2);
    const y = (v) => padY + (1 - (v - min) / (max - min)) * (H - padY * 2);
    let pts = '';
    for (let i = 0; i < data.length; i++) pts += `${i ? ' ' : ''}${x(data[i][0]).toFixed(1)},${y(Number(data[i][1])).toFixed(1)}`;
    const area = `${x(t0).toFixed(1)},${H - padY} ${pts} ${x(t1).toFixed(1)},${H - padY}`;
    const mid = (min + max) / 2;
    let grid = '';
    for (let i = 0; i < 4; i++) {
      const gy = padY + (i / 3) * (H - padY * 2);
      grid += `<line x1="${padX}" y1="${gy}" x2="${W - padX}" y2="${gy}" stroke="rgba(11,11,12,.08)" stroke-dasharray="2 4"/>`;
    }
    svg.innerHTML = `${grid}
      <polygon points="${area}" fill="rgba(233,67,65,.08)"/>
      <polyline points="${pts}" fill="none" stroke="#E94341" stroke-width="2.5" stroke-linejoin="round" stroke-linecap="round"/>
      <circle cx="${x(t0)}" cy="${y(Number(data[0][1]))}" r="4" fill="#0B0B0C"/>
      <circle cx="${x(t1)}" cy="${y(Number(data[data.length - 1][1]))}" r="4" fill="#E94341"/>
      <text x="${padX}" y="14" font-family="Plex Mono, monospace" font-size="10" fill="#66666A">${max.toFixed(1)}°</text>
      <text x="${padX}" y="${H - 5}" font-family="Plex Mono, monospace" font-size="10" fill="#66666A">${min.toFixed(1)}°</text>`;
    $('timelineTitle').textContent = job.name;
    $('timelineMeta').textContent = `${fmtDuration(t1 - t0)} · ${data.length} samples · ${Math.round(max - min)}° travel`;
  }

  // ---------------------------------------------------------------------
  // Triggers / inputs
  // ---------------------------------------------------------------------
  const INPUT_PINS = ['D0', 'D1', 'D7', 'D8'];
  const INPUT_ACTIONS = [
    [0, 'No action (monitor only)'],
    [1, 'Hold locally'],
    [2, 'Pause / resume replay'],
    [3, 'Start / stop replay'],
    [4, 'Run only while closed'],
  ];

  function buildInputs(status) {
    const key = `${status.info.configured}|${status.motion.ioCapable}`;
    if (S.inputsBuiltFor === key) return;
    S.inputsBuiltFor = key;
    const ioOk = status.motion.ioCapable && status.info.configured;
    $('ioUnavailable').classList.toggle('hidden', ioOk);
    $('inputsGrid').classList.toggle('hidden', !ioOk);
    if (!ioOk) { $('inputsGrid').innerHTML = ''; return; }
    $('inputsGrid').innerHTML = status.motion.inputs.map((inp, i) => `
      <article class="card input-card" data-index="${i}">
        <div class="input-head"><span class="input-pin">${inp.pin}</span><span class="input-live" id="inputLive${i}"><i class="dot"></i><span>Inactive</span></span></div>
        <label class="check-line"><input type="checkbox" id="in${i}Enabled"><span>Enable this input</span></label>
        <label class="check-line"><input type="checkbox" id="in${i}ActiveLow"><span>Contact closes to GND (active low)</span></label>
        <label class="field compact"><span>When the contact closes</span><select id="in${i}Action">${INPUT_ACTIONS.map(([v, l]) => `<option value="${v}">${l}</option>`).join('')}</select></label>
        <label class="field compact"><span>Debounce <small>milliseconds</small></span><input id="in${i}Debounce" type="number" min="0" max="500" step="10" value="30"></label>
        <div class="form-action row-gap"><button class="btn btn-dark btn-small" id="in${i}Save">Save input</button></div>
      </article>`).join('');

    for (let i = 0; i < 4; i++) {
      const inp = status.motion.inputs[i];
      $('in' + i + 'Enabled').checked = Boolean(inp.enabled);
      $('in' + i + 'ActiveLow').checked = inp.enabled ? Boolean(inp.activeLow) : true;
      $('in' + i + 'Action').value = String(inp.action || 0);
      $('in' + i + 'Debounce').value = inp.debounceMs || 30;
      $('in' + i + 'Save').addEventListener('click', () => saveInput(i));
    }
  }

  async function saveInput(i) {
    const enabled = $('in' + i + 'Enabled').checked;
    const activeLow = $('in' + i + 'ActiveLow').checked;
    const action = Number($('in' + i + 'Action').value) || 0;
    const debounce = clamp(Number($('in' + i + 'Debounce').value) || 0, 0, 500);
    const cfg = ((enabled ? 1 : 0) | (activeLow ? 2 : 0) | ((action & 7) << 2) | ((Math.round(debounce) & 0x1FF) << 7)) & 0xFFFF;
    await run(() => api('/api/input', { index: i, cfg }), `Input ${INPUT_PINS[i]} saved`);
  }

  function renderTriggersLive(s) {
    buildInputs(s);
    if (!s.motion.ioCapable) return;
    let anyActive = false;
    s.motion.inputs.forEach((inp, i) => {
      const el = $('inputLive' + i);
      if (!el) return;
      el.classList.toggle('on', Boolean(inp.active));
      el.querySelector('span').textContent = inp.enabled ? (inp.active ? 'Active · closed' : 'Ready · open') : 'Disabled';
      const card = el.closest('.input-card');
      if (card) card.classList.toggle('armed', Boolean(inp.enabled));
      if (inp.active && inp.enabled) anyActive = true;
    });
    $('triggerDot').classList.toggle('hidden', !anyActive);
  }

  // ---------------------------------------------------------------------
  // Tuning
  // ---------------------------------------------------------------------
  function renderTuning(s) {
    const m = s.motion;
    $('diagLink').textContent = s.link.ok ? (s.link.v2 ? `Extended v${s.link.profile}` : 'Basic v1') : 'Offline';
    $('diagProfile').textContent = `0x${Number(s.link.caps || 0).toString(16).padStart(4, '0')}`;
    $('diagCounts').textContent = `${s.link.okCount} / ${s.link.errors}`;
    $('diagFault').textContent = `0x${Number(m.torqueFault || 0).toString(16).padStart(4, '0')}`;
    $('diagCal').textContent = Number(m.calFault || 0) === 0 ? 'OK (0)' : `Code ${m.calFault}`;
    $('diagLoop').textContent = `${m.loopName} / op ${m.opMode}`;
    $('diagOutputs').textContent = m.torqueCapable ? (m.outputsEnabled ? 'Enabled' : 'Released') : 'Driver default';
    $('diagRs485').textContent = `${s.rs485.framesRx} rx / ${s.rs485.framesTx} tx / ${s.rs485.exceptions} exc`;

    if (!S.tuningLoaded && !(document.activeElement && document.activeElement.closest('.tab-panel#tab-tuning'))) {
      $('tuneMaxSpeed').value = Math.round(m.maxVelocity || 500);
      $('tuneMaxAccel').value = Math.round(m.maxAcceleration || 100);
      $('tuneRunCurrent').value = m.runCurrent || 50;
      $('tuneStiffness').value = String(m.stiffness || 3);
      $('tuneCompliance').value = Math.round(m.complianceTorque || 0);
      $('tuneTorqueLimit').value = Math.round(m.torqueLimit || 100);
      $('tuneYield').value = Number(m.yieldBand || 2).toFixed(2);
      $('tuneKp').value = Number(m.kp || 0).toFixed(2);
      $('tuneKd').value = Number(m.kd || 0).toFixed(2);
      $('tuneKi').value = Number(m.ki || 0).toFixed(2);
      S.tuningLoaded = true;
    }
  }

  $('limitForm').addEventListener('submit', async (e) => {
    e.preventDefault();
    const body = {
      maxVelocity: Number($('tuneMaxSpeed').value),
      maxAcceleration: Number($('tuneMaxAccel').value),
      runCurrent: Math.round(Number($('tuneRunCurrent').value)),
    };
    const ok = await run(() => api('/api/config', body), 'Motion limits applied');
    if (ok) S.tuningLoaded = false;
  });
  $('complianceForm').addEventListener('submit', async (e) => {
    e.preventDefault();
    const body = {
      stiffness: Number($('tuneStiffness').value),
      complianceTorque: Number($('tuneCompliance').value),
      torqueLimit: Number($('tuneTorqueLimit').value),
      yieldBand: Number($('tuneYield').value),
    };
    const ok = await run(() => api('/api/config', body), 'Compliance limits applied');
    if (ok) S.tuningLoaded = false;
  });
  $('gainsForm').addEventListener('submit', async (e) => {
    e.preventDefault();
    if (!confirm('Manual gains replace the stiffness preset. Continue?')) return;
    const body = { kp: Number($('tuneKp').value), kd: Number($('tuneKd').value), ki: Number($('tuneKi').value) };
    const ok = await run(() => api('/api/config', body), 'Manual gains applied');
    if (ok) S.tuningLoaded = false;
  });

  // ---------------------------------------------------------------------
  // Settings
  // ---------------------------------------------------------------------
  function renderSettings(s) {
    const net = s.network;
    $('netApSsid').textContent = net.apSsid;
    $('netStationInfo').textContent = net.stationConnected ? `Home network: connected · ${net.stationIp}` : (net.stationSsid ? `Home network: not connected (${net.stationSsid})` : 'Home network: not configured');
    $('rsFramesRx').textContent = s.rs485.framesRx;
    $('rsFramesTx').textContent = s.rs485.framesTx;
    $('rsExceptions').textContent = s.rs485.exceptions;
    $('rsErrors').textContent = `${s.rs485.crcErrors} / ${s.rs485.timeouts}`;
    $('fwVersion').textContent = s.version;
    $('aboutAp').textContent = `${net.apSsid} · ${net.apIp}`;
    $('aboutHost').textContent = net.hostname;
    $('aboutMac').textContent = net.mac;
    $('aboutVersion').textContent = `${s.product} ${s.version}`;
    if (!S.settingsLoaded && !(document.activeElement && document.activeElement.closest('.tab-panel#tab-settings'))) {
      $('netName').value = net.name;
      $('netWifiSsid').value = net.stationSsid || '';
      $('rsEnabled').checked = Boolean(s.rs485.enabled);
      $('rsBaud').value = String(s.rs485.baud);
      $('rsUnit').value = s.rs485.unit;
      S.settingsLoaded = true;
    }
    // Reflect external setting changes when the RS485 form is not focused.
    if (!(document.activeElement && document.activeElement.closest('#rs485Form'))) {
      $('rsEnabled').checked = Boolean(s.rs485.enabled);
      $('rsBaud').value = String(s.rs485.baud);
      $('rsUnit').value = s.rs485.unit;
    }
  }

  $('networkForm').addEventListener('submit', async (e) => {
    e.preventDefault();
    const body = {
      name: $('netName').value.trim() || 'uStepper motor',
      password: $('netPassword').value,
      wifiSsid: $('netWifiSsid').value.trim(),
      wifiPass: $('netWifiPass').value,
    };
    const res = await run(() => api('/api/network', body));
    if (res) {
      $('netPassword').value = '';
      $('netWifiPass').value = '';
      S.settingsLoaded = false;
      toast(`Settings saved. The hotspot is restarting. Reconnect to ${res.apSsid} and log in with your password.`, 'warn', 15000);
    }
  });

  $('scanBtn').addEventListener('click', async () => {
    const btn = $('scanBtn');
    btn.disabled = true; btn.textContent = 'Scanning…';
    try {
      const res = await rawApi('/api/network/scan');
      const list = $('scanResults');
      const nets = (res.networks || []).filter((n) => n.ssid);
      list.innerHTML = nets.length ? nets.map((n) => `<button type="button" class="scan-item" data-ssid="${esc(n.ssid)}"><b>${esc(n.ssid)}</b><span>${n.rssi} dBm${n.secure ? ' · secured' : ''}</span></button>`).join('') : '<div class="scan-item">No 2.4 GHz networks found</div>';
      list.classList.remove('hidden');
      list.querySelectorAll('button').forEach((b) => b.addEventListener('click', () => { $('netWifiSsid').value = b.dataset.ssid; list.classList.add('hidden'); }));
    } catch (ex) { toast(ex.message, 'err'); }
    btn.disabled = false; btn.textContent = 'Scan nearby networks';
  });

  $('rs485Form').addEventListener('submit', async (e) => {
    e.preventDefault();
    const body = { enabled: $('rsEnabled').checked, baud: Number($('rsBaud').value), unit: Number($('rsUnit').value) };
    await run(() => api('/api/rs485', body), 'RS485 settings applied');
  });

  $('otaFile').addEventListener('change', (e) => {
    const file = e.target.files && e.target.files[0];
    e.target.value = '';
    if (!file) return;
    if (!confirm('Update the WiFi shield firmware now? Motion stops while the update is installed.')) return;
    otaUpload(file);
  });

  function otaUpload(file) {
    if (S.otaBusy) return;
    S.otaBusy = true;
    stopStream(false);
    $('otaProgressWrap').classList.remove('hidden');
    $('otaProgress').style.width = '0%';
    $('otaText').textContent = '0%';
    const xhr = new XMLHttpRequest();
    xhr.open('POST', '/api/ota', true);
    xhr.setRequestHeader('X-Auth', S.token);
    xhr.upload.onprogress = (ev) => {
      if (!ev.lengthComputable) return;
      const pct = Math.round((ev.loaded / ev.total) * 100);
      $('otaProgress').style.width = `${pct}%`;
      $('otaText').textContent = `${pct}%`;
    };
    xhr.onload = () => {
      S.otaBusy = false;
      if (xhr.status === 200) {
        $('otaText').textContent = 'Installed';
        toast('Firmware installed. The shield is restarting; log in again when it returns.', 'ok', 10000);
        setTimeout(() => location.reload(), 4500);
      } else {
        let msg = 'Update failed';
        try { msg = JSON.parse(xhr.responseText).error || msg; } catch (_) {}
        toast(msg, 'err', 8000);
        $('otaProgressWrap').classList.add('hidden');
      }
    };
    xhr.onerror = () => {
      S.otaBusy = false;
      $('otaProgressWrap').classList.add('hidden');
      toast('The connection dropped during upload. Check the shield and try again.', 'err', 8000);
    };
    const fd = new FormData();
    fd.append('firmware', file);
    xhr.send(fd);
  }

  async function resetDevice(eraseJobs) {
    const msg = eraseJobs ? 'Erase all settings and saved motions, then return to open setup?' : 'Reset settings and return to open setup? Saved motions are kept.';
    if (!confirm(msg)) return;
    const res = await run(() => api('/api/factory-reset', { eraseJobs }));
    if (res) {
      sessionStorage.removeItem('us_token');
      S.token = '';
      disconnectWs();
      toast('Resetting. Reconnect to the open uStepper hotspot, then reload this page.', 'warn', 12000);
      setTimeout(() => location.reload(), 5000);
    }
  }
  $('resetKeepBtn').addEventListener('click', () => resetDevice(false));
  $('resetEraseBtn').addEventListener('click', () => resetDevice(true));

  // ---------------------------------------------------------------------
  // Tabs
  // ---------------------------------------------------------------------
  document.querySelectorAll('.tab').forEach((tab) => tab.addEventListener('click', () => {
    if (S.stream) cancelAnyPointerStream();
    document.querySelectorAll('.tab').forEach((t) => {
      t.classList.toggle('active', t === tab);
      t.setAttribute('aria-selected', t === tab ? 'true' : 'false');
    });
    document.querySelectorAll('.tab-panel').forEach((p) => p.classList.toggle('active', p.id === `tab-${tab.dataset.tab}`));
    if (tab.dataset.tab === 'teach') { loadJobs(); if (S.status) { S.tuningLoaded = false; } }
    if (tab.dataset.tab === 'tuning') S.tuningLoaded = false;
  }));

  // Boot
  boot();
})();
