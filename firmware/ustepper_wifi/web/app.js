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
  const LOOP_LABELS = { 0: 'Open loop', 1: 'Closed loop', 2: 'Compliant', 3: 'Direct torque' };
  const MOTION_LABELS = { 0: 'Absolute Angle', 1: 'Speed', 3: 'Relative Angle' };
  const BRAKE_LABELS = { 0: 'Freewheel', 1: 'Cool brake', 2: 'Hard brake', 3: 'Compliant stop' };

  // ---------------------------------------------------------------------
  // Theme (light / dark)
  // ---------------------------------------------------------------------
  const THEME_KEY = 'us_theme';
  const themeMedia = window.matchMedia ? window.matchMedia('(prefers-color-scheme: dark)') : null;
  function currentTheme() {
    return document.documentElement.dataset.theme === 'dark' ? 'dark' : 'light';
  }
  function applyTheme(theme, persist = false) {
    const value = theme === 'dark' ? 'dark' : 'light';
    document.documentElement.dataset.theme = value;
    document.documentElement.style.colorScheme = value;
    if (persist) {
      try { localStorage.setItem(THEME_KEY, value); } catch (_) {}
    }
    const label = value === 'dark' ? 'Switch to light mode' : 'Switch to dark mode';
    document.querySelectorAll('.theme-toggle').forEach((btn) => {
      btn.setAttribute('aria-pressed', value === 'dark' ? 'true' : 'false');
      btn.setAttribute('aria-label', label);
      btn.title = label;
    });
  }
  function toggleTheme() {
    applyTheme(currentTheme() === 'dark' ? 'light' : 'dark', true);
  }
  document.querySelectorAll('.theme-toggle').forEach((btn) => btn.addEventListener('click', toggleTheme));
  if (themeMedia && themeMedia.addEventListener) {
    themeMedia.addEventListener('change', (event) => {
      let saved = null;
      try { saved = localStorage.getItem(THEME_KEY); } catch (_) {}
      if (!saved) applyTheme(event.matches ? 'dark' : 'light');
    });
  }
  applyTheme(currentTheme());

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
    leverActive: false,
    tuningLoaded: false,
    settingsLoaded: false,
    inputsBuiltFor: '',
    lastMode: '',
    targetDirty: false,
    complianceDirty: false,
    compliancePending: null,
    rs485Dirty: false,
    rs485Pending: null,
    homeLoaded: false,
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
          if (S.leverActive) {
            S.leverActive = false;
            resetLever();
          }
          stopStream(false);
        }
        toast(text, 'err', 6000);
        return;
      }
      if (msg.type === 'release') {
        const wasActive = Boolean(S.leverActive || S.stream);
        if (S.leverActive) {
          S.leverActive = false;
          resetLever();
        }
        stopStream(false);
        if (wasActive && msg.message) toast(msg.message, 'warn', 5000);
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

  async function refreshStatus() {
    try {
      const s = await rawApi('/api/status');
      applyStatus(s);
    } catch (_) {}
  }

  function homingResultText(result) {
    switch (Number(result)) {
      case 0: return '';
      case 1: return 'The homing settings are outside the allowed range.';
      case 2: return 'Homing is not available in the current S32 mode.';
      case 3: return 'The S32 was busy and did not start homing.';
      case 4: return 'An input condition is open, so homing was not started.';
      case 5: return 'A Hold input is active. Release the contact first.';
      case 6: return 'Homing was aborted.';
      case 7: return 'Homing timed out before the end stop was found.';
      default: return 'Homing failed.';
    }
  }

  function computeStateLabel(s) {
    const m = s.motion;
    if (!s.info.configured) return ['Setup', 'warn'];
    if (!s.link.ok) return ['S32 offline', 'bad'];
    if (m.torqueCapable && !m.torqueReady) return ['Calibration needed', 'bad'];
    if (m.homing && m.homing.active) return ['Homing', 'warn'];
    if (s.playback.active) return [s.playback.paused ? 'Replay paused' : 'Replaying', s.playback.paused ? 'warn' : 'ok'];
    if (s.recording.active) return ['Recording', 'warn'];
    if (m.stream.active) return [m.stream.control === 1 ? 'Following target' : m.stream.control === 2 ? 'Speed control' : 'Direct torque', 'ok'];
    if (m.moving) return ['Moving', 'ok'];
    if (m.loopMode === 3) return ['Direct torque', 'ok'];
    if (m.loopMode === 2) return ['Compliant', 'ok'];
    if (m.brakeMode === 0) return ['Freewheel', ''];
    if (m.loopMode === 0) return ['Open loop', 'ok'];
    return ['Closed loop', 'ok'];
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
      b.push(['info', '<b>Basic S32 Modbus firmware detected.</b> Position, speed and standard compliant registers work. Buffered replay and inputs need the extended profile on the S32.']);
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
    const homingActive = Boolean(m.homing && m.homing.active);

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
      if (S.stream || S.leverActive) {
        releaseLever();
        stopStream(false);
        toast('A Hold input is active. Release the contact and press a control again.', 'warn', 5000);
      }
    } else if (!S.stream && S.leverActive) {
      resetLever();
    }
    if (S.leverActive && (homingActive || m.loopMode === 3 || !s.link.ok)) {
      releaseLever();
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
  function setOptionDisabled(select, value, disabled) {
    const opt = select.querySelector(`option[value="${value}"]`);
    if (opt) opt.disabled = disabled;
  }

  function renderControl(s) {
    const m = s.motion;
    const homing = m.homing || { capable: false, active: false, state: 0, result: 0 };
    const homingActive = Boolean(homing.active);
    const linked = s.link.ok && s.info.configured;
    const canMove = linked && !homingActive;
    const torqueReady = m.torqueReady;
    const streamOk = m.streamCapable && canMove;
    const holdNow = (m.inputs || []).some((inp) => inp.enabled && inp.action === 1 && (inp.active || inp.stateRaw));

    $('positionValue').textContent = num(m.position, 2);
    $('positionHint').textContent = homingActive ? 'Searching for the end stop' : (m.loopMode === 2 || m.loopMode === 3 ? 'Actual torque-frame position' : 'Actual shaft position');
    $('heroSpeed').innerHTML = `${num(m.velocityRpm, 1)} <small>RPM</small>`;
    $('heroMode').textContent = m.loopMode === 3 ? 'Direct torque' : (MOTION_LABELS[m.opMode] || '—');
    $('heroTorque').innerHTML = `${num(m.torque, 1)} <small>%</small>`;
    $('heroCurrent').innerHTML = `${num(m.current, 2)} <small>A</small>`;
    const ownerText = homingActive ? 'HOMING' : s.playback.active ? 'REPLAY' : m.owner === 'rs485' ? 'RS485 MASTER' : m.stream.active ? 'LIVE CONTROL' : 'LIVE';
    $('heroOwner').textContent = ownerText;

    const showTarget = m.opMode === 0 && m.loopMode !== 3 && !homingActive;
    const uiTarget = showTarget ? Number(m.targetAngle) : Number(m.position);
    const actualPct = clamp(((Number(m.position) + 180) / 360) * 100, 0, 100);
    const targetPct = clamp(((uiTarget + 180) / 360) * 100, 0, 100);
    $('actualMarker').style.left = `${actualPct}%`;
    $('targetMarker').style.left = `${targetPct}%`;
    $('targetMarker').style.opacity = showTarget ? '1' : '0';

    // Canonical mode selectors, reflecting the actual S32 readback.
    const loopSel = $('loopModeSelect');
    const motionSel = $('motionModeSelect');
    const brakeSel = $('brakeModeSelect');
    loopSel.value = String(m.loopMode);
    motionSel.value = String(m.opMode);
    brakeSel.value = String(m.brakeMode);

    const loopDisabled = !canMove || holdNow;
    loopSel.disabled = loopDisabled;
    motionSel.disabled = !canMove || holdNow || m.loopMode === 3;
    brakeSel.disabled = !canMove || holdNow;

    const torqueUnavailable = !m.torqueCapable || !torqueReady;
    setOptionDisabled(loopSel, '2', torqueUnavailable);
    setOptionDisabled(loopSel, '3', torqueUnavailable);
    const brakeUnavailableInTorque = m.loopMode === 2 || m.loopMode === 3;
    setOptionDisabled(brakeSel, '1', brakeUnavailableInTorque);
    setOptionDisabled(brakeSel, '2', brakeUnavailableInTorque);
    setOptionDisabled(brakeSel, '3', !torqueReady);
    loopSel.title = torqueUnavailable ? 'Compliant and Direct torque need a successful TORQUE calibration' : '';
    motionSel.title = m.loopMode === 3 ? 'Motion mode is not used in Direct torque' : '';
    brakeSel.title = brakeUnavailableInTorque ? 'Cool brake and Hard brake are step-driver modes and are not available in Compliant or Direct torque' : (!torqueReady ? 'Compliant stop needs a successful TORQUE calibration' : '');

    const help = [];
    if (m.loopMode === 0) help.push('Open loop runs the step driver without encoder correction.');
    else if (m.loopMode === 1) help.push('Closed loop uses encoder position and speed control.');
    else if (m.loopMode === 2) help.push('Compliant holds the target softly and yields above its force limit.');
    else help.push('Direct torque applies the torque slider value directly.');
    if (m.loopMode === 2 || m.loopMode === 3) help.push('Only Freewheel and Compliant stop are available for brake mode.');
    if (m.loopMode === 3) help.push('Motion mode is not used in Direct torque.');
    if (m.brakeMode === 2) help.push(`Hard brake uses the current Run current (${Math.round(Number(m.runCurrent) || 0)}%).`);
    $('modeHelp').textContent = help.join(' ');

    // Control sets: lever for Open/Closed/Compliant, torque slider for Direct torque.
    const leverOk = canMove && !holdNow && m.streamCapable && m.loopMode !== 3;
    const forceOk = canMove && !holdNow && m.streamCapable && m.loopMode === 3;
    $('leverControls').classList.toggle('hidden', m.loopMode === 3);
    $('forceControls').classList.toggle('hidden', m.loopMode !== 3);
    $('angleControls').classList.toggle('hidden', m.loopMode === 3);

    let title = 'Absolute Angle';
    let hint = 'Set a target angle and move to it. The lever is available for manual speed.';
    if (m.loopMode === 3) {
      title = 'Direct torque';
      hint = 'Hold the torque slider to apply force. Release stops with the selected brake mode.';
    } else if (m.opMode === 1) {
      title = 'Speed';
      hint = 'Pull the lever left or right. Release returns to centre and stops.';
    } else if (m.opMode === 3) {
      title = 'Relative Angle';
      hint = 'Enter an angle and move by that amount. The target box gives an absolute move.';
    }
    $('controlTitle').textContent = title;
    $('controlHint').textContent = hint;

    let disabledMsg = '';
    if (!linked) disabledMsg = 'Connect to the S32 to control the motor.';
    else if (homingActive) disabledMsg = 'Homing is running. Use Abort homing or Stop before moving manually.';
    else if (holdNow) disabledMsg = 'A Hold input is active. Release the contact first.';
    else if (m.loopMode !== 3 && !m.streamCapable) disabledMsg = 'The speed lever needs the extended S32 profile. Angle moves and homing still work.';
    $('controlDisabled').textContent = disabledMsg;
    $('controlDisabled').classList.toggle('hidden', !disabledMsg);

    $('speedLever').disabled = !leverOk;
    $('forceSlider').disabled = !forceOk;
    $('goBtn').disabled = !canMove || holdNow;
    $('relBtn').disabled = !canMove || holdNow;
    document.querySelectorAll('[data-rel]').forEach((b) => { b.disabled = !canMove || holdNow; });

    const maxSpeed = Math.max(10, Math.round(m.maxVelocity || 500));
    $('leverMin').textContent = `−${maxSpeed} RPM`;
    $('leverMax').textContent = `+${maxSpeed} RPM`;
    if (!S.leverActive) {
      $('speedLever').value = 0;
      updateLeverLabel();
    }

    // Target angle field follows status unless the operator is editing it.
    const modeKey = `${m.loopMode}|${m.opMode}|${homingActive ? 1 : 0}`;
    if (S.lastMode !== modeKey) {
      const firstRender = S.lastMode === '';
      S.lastMode = modeKey;
      S.targetDirty = false;
      // Only initialise the target field on first render. Switching to Relative
      // Angle or Speed must not overwrite it with the live shaft position while
      // a relative move is already underway.
      if (firstRender && document.activeElement !== $('targetInput')) {
        const v = m.opMode === 0 ? Number(m.targetAngle) : Number(m.position);
        $('targetInput').value = (Number.isFinite(v) ? v : 0).toFixed(1);
      }
    }
    if (!S.targetDirty && document.activeElement !== $('targetInput') && m.opMode === 0 && Number.isFinite(Number(m.targetAngle))) {
      $('targetInput').value = Number(m.targetAngle).toFixed(1);
    }
    $('angleHint').textContent = m.loopMode === 3 ? 'Angle moves need Closed loop or Compliant.' : 'Move to target selects Absolute Angle. Turn by selects Relative Angle.';

    $('forceLimit').textContent = `${num(m.torqueLimit || 100, 0)}%`;
    if (document.activeElement !== $('forceSlider') && (!S.stream || S.stream.control !== 3)) {
      const maxTorque = Math.max(1, Math.min(100, Number(m.torqueLimit || 100)));
      $('forceSlider').min = -maxTorque; $('forceSlider').max = maxTorque;
      $('forceSlider').value = clamp(Number($('forceInput').value) || 10, -maxTorque, maxTorque);
    }

    // Compliant feel.
    const feelOk = linked && torqueReady;
    document.querySelectorAll('#stiffnessSeg button').forEach((b) => {
      b.classList.toggle('active', Number(b.dataset.level) === Number(m.stiffness));
      b.disabled = !feelOk;
    });
    $('feelUnavailable').classList.toggle('hidden', feelOk);
    $('complianceSlider').disabled = !feelOk;
    const complianceEditing = S.complianceDirty || document.activeElement === $('complianceSlider');
    if (S.compliancePending) {
      const pending = S.compliancePending;
      const confirmed = Math.abs(Number(m.complianceTorque) - pending.value) < 0.75;
      if (confirmed || Date.now() - pending.at > 1200) {
        S.compliancePending = null;
      }
    }
    if (!complianceEditing && !S.compliancePending) {
      $('complianceSlider').value = m.complianceTorque;
      $('complianceOut').textContent = `${Math.round(m.complianceTorque)}%`;
    }
    $('stiffnessSeg').style.opacity = feelOk ? '1' : '.45';

    // Homing panel.
    const homeCapable = Boolean(homing.capable);
    const homeInputsDisabled = !linked || !homeCapable || homingActive;
    $('homeDir').disabled = homeInputsDisabled;
    $('homeVel').disabled = homeInputsDisabled;
    $('homeThr').disabled = homeInputsDisabled;
    $('homeTimeout').disabled = homeInputsDisabled;
    $('homeSaveBtn').disabled = homeInputsDisabled;
    $('homeBtn').disabled = !canMove || holdNow || !homeCapable;
    $('abortHomeBtn').classList.toggle('hidden', !homingActive);
    $('abortHomeBtn').disabled = !linked || !homeCapable || !homingActive;

    const homeState = homingActive ? 'Homing' : homing.state === 2 ? 'Completed' : homing.state === 3 ? 'Failed' : 'Idle';
    $('homeBadge').textContent = homeState;
    $('homeBadge').className = `state-badge ${homingActive ? 'warn' : homing.state === 2 ? 'ok' : homing.state === 3 ? 'err' : ''}`;

    if (!(document.activeElement && document.activeElement.closest('.home-form'))) {
      const hv = homing.configuredVelocity ?? homing.velocity ?? 40;
      const hd = homing.configuredDirection ?? homing.direction ?? 1;
      const ht = homing.configuredThreshold ?? homing.threshold ?? 4;
      const hto = homing.configuredTimeout ?? homing.timeout ?? 60;
      $('homeVel').value = hv;
      $('homeDir').value = String(Number(hd) === 0 ? 0 : 1);
      $('homeThr').value = Math.round(Number(ht));
      $('homeTimeout').value = hto;
    }
    if (!linked) {
      $('homeNote').textContent = 'Connect to the S32 to configure homing.';
    } else if (!homeCapable) {
      $('homeNote').textContent = 'Homing needs extended S32 firmware with homing support. Update the S32 sketch to enable it.';
    } else if (homingActive) {
      $('homeNote').textContent = 'Homing is running. The shaft is moving toward the end stop. Use Abort homing or Stop to cancel.';
    } else {
      $('homeNote').textContent = 'Homing moves toward a mechanical end stop until StallGuard detects a stall, then sets that position as 0°. From Compliant or Direct torque it uses Closed loop while homing and restores the previous mode afterwards.';
    }
    const homeErr = homing.state === 3 && Number(homing.result) !== 0 ? homingResultText(homing.result) : '';
    $('homeError').textContent = homeErr;
    $('homeError').classList.toggle('hidden', !homeErr);

    // Quick actions.
    $('freeBtn').disabled = !linked;
    $('zeroBtn').disabled = !canMove;
    $('clearFaultBtn').disabled = !linked || !m.torqueCapable;
    $('outputsState').textContent = !m.torqueCapable ? 'Not available in this mode' : (m.outputsEnabled ? 'Enabled' : 'Released (freewheel)');
    $('outputsState').className = `state-badge ${m.torqueCapable ? (m.outputsEnabled ? 'ok' : 'warn') : ''}`;

    // Telemetry.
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

  // Spring-return speed lever. Centre is zero, travel left/right is linear in RPM.
  function leverMaxRpm() {
    return Math.max(10, Math.round(Number(S.status?.motion?.maxVelocity) || 500));
  }

  function leverRpm() {
    const raw = Number($('speedLever').value) || 0;
    return (raw / 100) * leverMaxRpm();
  }

  function updateLeverLabel() {
    const rpm = leverRpm();
    const rounded = Math.round(rpm);
    $('leverValue').textContent = `${rounded > 0 ? '+' : ''}${rounded} RPM`;
  }

  function resetLever() {
    const el = $('speedLever');
    if (!el) return;
    el.value = 0;
    updateLeverLabel();
  }

  function releaseLever() {
    S.leverActive = false;
    resetLever();
    if (S.stream && S.stream.control === 2) stopStream(true);
    else if (S.stream) stopStream(true);
  }

  async function activateLever() {
    const s = S.status;
    const m = s?.motion;
    if (!s || !s.link.ok || !s.info.configured) {
      toast('Connect to the S32 to use the speed lever.', 'err');
      return false;
    }
    if (m.homing && m.homing.active) {
      toast('Homing is running. Wait for it to finish or stop it first.', 'warn');
      return false;
    }
    if (m.loopMode === 3) {
      toast('Select Closed loop or Compliant to use the speed lever.', 'warn');
      return false;
    }
    if (!m.streamCapable) {
      toast('The speed lever needs the extended S32 firmware.', 'err');
      return false;
    }
    if ((m.inputs || []).some((inp) => inp.enabled && inp.action === 1 && (inp.active || inp.stateRaw))) {
      toast('A Hold input is active. Release the contact first.', 'warn');
      return false;
    }
    if (S.leverActive) {
      if (!S.stream) startStream(2, leverRpm, true);
      return true;
    }
    S.leverActive = true;
    if (m.opMode !== 1) {
      const res = await run(() => api('/api/control/motion-mode', { mode: 1 }));
      if (!res) {
        S.leverActive = false;
        resetLever();
        return false;
      }
      S.status = { ...s, motion: { ...m, opMode: 1 } };
    }
    if (!S.leverActive) return false;
    startStream(2, leverRpm, true);
    return true;
  }

  const speedLever = $('speedLever');
  speedLever.addEventListener('pointerdown', (e) => {
    if (e.button !== undefined && e.button !== 0) return;
    try { speedLever.setPointerCapture?.(e.pointerId); } catch (_) {}
    activateLever().then((ok) => {
      if (!ok) { S.leverActive = false; resetLever(); }
    });
  });
  speedLever.addEventListener('input', () => {
    updateLeverLabel();
    if (S.leverActive && S.stream && S.stream.control === 2) {
      sendStream(2, leverRpm());
    }
  });
  speedLever.addEventListener('pointerup', releaseLever);
  speedLever.addEventListener('pointercancel', releaseLever);
  speedLever.addEventListener('lostpointercapture', releaseLever);
  speedLever.addEventListener('blur', () => { if (S.leverActive) releaseLever(); });

  // Torque slider (hold-to-run) for Direct torque.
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

  function cancelAllHolds() {
    document.querySelectorAll('.hold-btn').forEach((b) => { if (b._resetHold) b._resetHold(); });
    if (S.leverActive) releaseLever();
    if (S.stream) cancelAnyPointerStream();
  }
  window.addEventListener('blur', cancelAllHolds);
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) cancelAllHolds();
  });

  // Canonical mode selectors.
  async function changeMode(path, mode, okMessage) {
    if (S.leverActive) releaseLever();
    stopStream(true);
    const res = await run(() => api(path, { mode }), okMessage);
    if (!res) {
      if (S.status) applyStatus(S.status);
      return;
    }
    await refreshStatus();
  }

  $('loopModeSelect').addEventListener('change', (e) => {
    const mode = Number(e.target.value);
    changeMode('/api/control/loop-mode', mode, `Loop mode: ${LOOP_LABELS[mode] || mode}`);
  });
  $('motionModeSelect').addEventListener('change', (e) => {
    const mode = Number(e.target.value);
    changeMode('/api/control/motion-mode', mode, `Motion mode: ${MOTION_LABELS[mode] || mode}`);
  });
  $('brakeModeSelect').addEventListener('change', (e) => {
    const mode = Number(e.target.value);
    changeMode('/api/control/brake-mode', mode, `Brake mode: ${BRAKE_LABELS[mode] || mode}`);
  });

  $('freeBtn').addEventListener('click', async () => {
    if (S.leverActive) releaseLever();
    stopStream(false);
    const res = await run(() => api('/api/control/free'), 'Motor outputs are free');
    if (res) await refreshStatus();
  });
  $('stopBtn').addEventListener('click', stopEverything);
  async function stopEverything() {
    if (S.leverActive) releaseLever();
    stopStream(false);
    S.targetDirty = false;
    await run(() => api('/api/control/stop'), 'Stop applied');
    await refreshStatus();
  }

  async function moveAbsolute() {
    const value = Number($('targetInput').value);
    if (!Number.isFinite(value)) { toast('Enter a valid target angle.', 'err'); return; }
    if (S.leverActive) releaseLever();
    stopStream(false);
    const r = await run(() => api('/api/control/move', { value, relative: false }), 'Moving to target');
    if (r) {
      S.targetDirty = false;
      await refreshStatus();
    }
  }

  async function moveRelative(value) {
    if (!Number.isFinite(value)) { toast('Enter a valid relative angle.', 'err'); return; }
    if (S.leverActive) releaseLever();
    stopStream(false);
    const r = await run(() => api('/api/control/move', { value, relative: true }), `Turning ${value}°`);
    if (r) await refreshStatus();
  }

  $('goBtn').addEventListener('click', moveAbsolute);
  $('relBtn').addEventListener('click', () => moveRelative(Number($('relInput').value)));
  $('targetInput').addEventListener('input', () => { S.targetDirty = true; });
  $('targetInput').addEventListener('keydown', (e) => { if (e.key === 'Enter') { e.preventDefault(); moveAbsolute(); } });
  $('relInput').addEventListener('keydown', (e) => { if (e.key === 'Enter') { e.preventDefault(); moveRelative(Number($('relInput').value)); } });
  document.querySelectorAll('[data-rel]').forEach((b) => b.addEventListener('click', () => moveRelative(Number(b.dataset.rel))));

  // Homing settings and actions.
  function homingFormBody() {
    const body = {
      homingVelocity: Number($('homeVel').value),
      homingDirection: Number($('homeDir').value),
      homingThreshold: Math.round(Number($('homeThr').value)),
      homingTimeout: Math.round(Number($('homeTimeout').value)),
    };
    if (!Number.isFinite(body.homingVelocity) || body.homingVelocity < 10 || body.homingVelocity > 1000) {
      throw new Error('Homing velocity must be 10 to 1000 RPM.');
    }
    if (!Number.isFinite(body.homingThreshold) || body.homingThreshold < -64 || body.homingThreshold > 63) {
      throw new Error('Homing threshold must be between -64 and 63.');
    }
    if (!Number.isFinite(body.homingTimeout) || body.homingTimeout < 1 || body.homingTimeout > 600) {
      throw new Error('Homing timeout must be 1 to 600 seconds.');
    }
    return body;
  }

  $('homeSaveBtn').addEventListener('click', async () => {
    let body;
    try { body = homingFormBody(); } catch (e) { toast(e.message, 'err'); return; }
    await run(async () => {
      await api('/api/config', body);
      await refreshStatus();
    }, 'Homing settings saved');
  });

  $('homeBtn').addEventListener('click', async () => {
    let body;
    try { body = homingFormBody(); } catch (e) { toast(e.message, 'err'); return; }
    if (S.leverActive) releaseLever();
    stopStream(false);
    await run(async () => {
      await api('/api/config', body);
      const r = await api('/api/control/home', {});
      await refreshStatus();
      return r;
    }, 'Homing started');
  });

  $('abortHomeBtn').addEventListener('click', async () => {
    await run(async () => {
      const r = await api('/api/control/home-abort', {});
      await refreshStatus();
      return r;
    }, 'Homing aborted');
  });

  document.querySelectorAll('#stiffnessSeg button').forEach((b) => b.addEventListener('click', () => {
    run(() => api('/api/config', { stiffness: Number(b.dataset.level) }), 'Stiffness updated');
  }));
  const complianceSlider = $('complianceSlider');
  complianceSlider.addEventListener('pointerdown', () => { S.complianceDirty = true; });
  complianceSlider.addEventListener('keydown', () => { S.complianceDirty = true; });
  complianceSlider.addEventListener('input', () => {
    S.complianceDirty = true;
    S.compliancePending = null;
    $('complianceOut').textContent = `${complianceSlider.value}%`;
  });
  complianceSlider.addEventListener('blur', () => { S.complianceDirty = false; });
  complianceSlider.addEventListener('change', async () => {
    const value = Number(complianceSlider.value);
    S.complianceDirty = false;
    S.compliancePending = { value, at: Date.now() };
    const ok = await run(async () => {
      await api('/api/config', { complianceTorque: value });
      return true;
    }, 'Spring force updated');
    if (!ok) {
      S.compliancePending = null;
      if (S.status) applyStatus(S.status);
      return;
    }
    if (S.status && S.status.motion) S.status.motion.complianceTorque = value;
    $('complianceSlider').value = value;
    $('complianceOut').textContent = `${Math.round(value)}%`;
  });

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
      $('playNote').textContent = 'Replay starts from the current shaft position and follows the recorded path as offsets, so it never jumps at the start. Replay runs in Compliant loop when compliant control is ready.';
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
      svg.innerHTML = '<line x1="20" y1="150" x2="780" y2="150" stroke="var(--line-strong)"/><text x="400" y="92" text-anchor="middle" font-family="Plex Mono, monospace" font-size="13" fill="var(--muted)">No recording selected</text>';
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
      grid += `<line x1="${padX}" y1="${gy}" x2="${W - padX}" y2="${gy}" stroke="var(--line)" stroke-dasharray="2 4"/>`;
    }
    svg.innerHTML = `${grid}
      <polygon points="${area}" fill="rgba(233,67,65,.08)"/>
      <polyline points="${pts}" fill="none" stroke="#E94341" stroke-width="2.5" stroke-linejoin="round" stroke-linecap="round"/>
      <circle cx="${x(t0)}" cy="${y(Number(data[0][1]))}" r="4" fill="var(--text)"/>
      <circle cx="${x(t1)}" cy="${y(Number(data[data.length - 1][1]))}" r="4" fill="#E94341"/>
      <text x="${padX}" y="14" font-family="Plex Mono, monospace" font-size="10" fill="var(--muted)">${max.toFixed(1)}°</text>
      <text x="${padX}" y="${H - 5}" font-family="Plex Mono, monospace" font-size="10" fill="var(--muted)">${min.toFixed(1)}°</text>`;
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
    $('diagLoop').textContent = `${LOOP_LABELS[m.loopMode] || m.loopName} / ${MOTION_LABELS[m.opMode] || `op ${m.opMode}`}`;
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
    // Reflect external setting changes unless the operator is editing the form
    // or a just-submitted change is still waiting for the status echo.
    if (S.rs485Pending) {
      const pending = S.rs485Pending;
      const rs = s.rs485 || {};
      const confirmed = Boolean(rs.enabled) === Boolean(pending.enabled) &&
        Number(rs.baud) === Number(pending.baud) &&
        Number(rs.unit) === Number(pending.unit);
      if (confirmed || Date.now() - pending.at > 2000) S.rs485Pending = null;
      else {
        $('rsEnabled').checked = Boolean(pending.enabled);
        $('rsBaud').value = String(pending.baud);
        $('rsUnit').value = pending.unit;
      }
    }
    if (!S.rs485Dirty && !S.rs485Pending && !(document.activeElement && document.activeElement.closest('#rs485Form'))) {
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

  ['rsEnabled', 'rsBaud', 'rsUnit'].forEach((id) => {
    $(id).addEventListener('input', () => { S.rs485Dirty = true; });
    $(id).addEventListener('change', () => { S.rs485Dirty = true; });
  });
  $('rs485Form').addEventListener('submit', async (e) => {
    e.preventDefault();
    const body = { enabled: $('rsEnabled').checked, baud: Number($('rsBaud').value), unit: Number($('rsUnit').value) };
    S.rs485Dirty = true;
    const ok = await run(async () => {
      await api('/api/rs485', body);
      return true;
    }, 'RS485 settings applied');
    if (!ok) return;
    S.rs485Dirty = false;
    S.rs485Pending = { ...body, at: Date.now() };
    if (S.status && S.status.rs485) Object.assign(S.status.rs485, body);
    await refreshStatus();
    const st = S.status && S.status.rs485;
    if (st && (Boolean(st.enabled) !== Boolean(body.enabled) ||
        Number(st.baud) !== body.baud || Number(st.unit) !== body.unit)) {
      S.rs485Pending = null;
      S.rs485Dirty = false;
      renderSettings(S.status);
      toast('The shield did not accept the RS485 settings.', 'err', 6000);
    }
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
        toast('Firmware installed. The shield is restarting. Log in again when it returns.', 'ok', 10000);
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
