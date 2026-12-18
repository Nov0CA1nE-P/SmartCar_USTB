window.SHOWCASE_DEMOS = (function () {
  function clamp(v, lo, hi) {
    return v < lo ? lo : (v > hi ? hi : v);
  }

  function wrapDemoCard(id, title, subtitle, assumption, bodyHtml) {
    return `
      <div class="demo-card" id="${id}">
        <div class="demo-header">
          <div>
            <strong>${title}</strong>
            <div style="font-size:12px;color:#475569;">${subtitle}</div>
          </div>
          <span class="badge badge-amber">理论模拟（非实车测量）</span>
        </div>
        ${bodyHtml}
        <div class="demo-assumption"><strong>模型假设与适用范围：</strong>${assumption}</div>
      </div>
    `;
  }

  function initNonlinearP(container) {
    container.innerHTML = wrapDemoCard(
      "demo-nl-p",
      "演示 1A：线性 P vs 非线性二次项 P 输出曲线",
      "直接复现 Control_ServoByTurningCenter 输出公式 u = Kp*e + Kp2*e*|e|（含死区与 ±160 限幅）",
      "假定 D=0、Ki=0；对应舵机开环/视觉外环静态映射，未包含机械转向迟滞与轮胎侧偏动力学。",
      `
        <div class="demo-controls">
          <label>Kp: <input id="nlp-kp" type="range" min="0.8" max="3.0" step="0.05" value="1.85" /> <span id="nlp-kp-v">1.85</span></label>
          <label>Kp2: <input id="nlp-kp2" type="range" min="0" max="0.04" step="0.002" value="0.018" /> <span id="nlp-kp2-v">0.018</span></label>
          <label>死区:
            <select id="nlp-dead">
              <option value="4" selected>普通道路 (4)</option>
              <option value="7">直线走廊 (7)</option>
            </select>
          </label>
          <label>测试偏差 e (px): <input id="nlp-err" type="range" min="-60" max="60" step="1" value="20" /> <span id="nlp-err-v">+20</span></label>
        </div>
        <canvas id="nlp-canvas" class="demo-canvas" width="900" height="270"></canvas>
        <div id="nlp-readout" class="demo-readout"></div>
      `
    );

    const kpEl = container.querySelector("#nlp-kp");
    const kp2El = container.querySelector("#nlp-kp2");
    const deadEl = container.querySelector("#nlp-dead");
    const errEl = container.querySelector("#nlp-err");
    const canvas = container.querySelector("#nlp-canvas");
    const readout = container.querySelector("#nlp-readout");
    const ctx = canvas.getContext("2d");

    function draw() {
      const kp = parseFloat(kpEl.value);
      const kp2 = parseFloat(kp2El.value);
      const dead = parseFloat(deadEl.value);
      const errProbe = parseFloat(errEl.value);
      container.querySelector("#nlp-kp-v").textContent = kp.toFixed(2);
      container.querySelector("#nlp-kp2-v").textContent = kp2.toFixed(3);
      container.querySelector("#nlp-err-v").textContent = (errProbe >= 0 ? "+" : "") + errProbe.toFixed(0);

      const W = canvas.width, H = canvas.height;
      ctx.clearRect(0, 0, W, H);
      const pad = { l: 58, r: 24, t: 20, b: 34 };
      const pw = W - pad.l - pad.r, ph = H - pad.t - pad.b;
      const xToPx = (e) => pad.l + ((e + 60) / 120) * pw;
      const yToPx = (u) => pad.t + ((200 - u) / 400) * ph;

      // Saturation zones |u| > 160
      ctx.fillStyle = "#fff1f2";
      ctx.fillRect(pad.l, pad.t, pw, yToPx(160) - pad.t);
      ctx.fillRect(pad.l, yToPx(-160), pw, pad.t + ph - yToPx(-160));

      // Axes & grid
      ctx.strokeStyle = "#cbd5e1";
      ctx.lineWidth = 1;
      [-160, -80, 0, 80, 160].forEach((u) => {
        const y = yToPx(u);
        ctx.beginPath(); ctx.moveTo(pad.l, y); ctx.lineTo(pad.l + pw, y); ctx.stroke();
        ctx.fillStyle = "#64748b"; ctx.font = "11px monospace";
        ctx.fillText(String(u), 16, y + 4);
      });
      [-60, -40, -20, 0, 20, 40, 60].forEach((e) => {
        const x = xToPx(e);
        ctx.beginPath(); ctx.moveTo(x, pad.t); ctx.lineTo(x, pad.t + ph); ctx.stroke();
        ctx.fillStyle = "#64748b"; ctx.font = "11px monospace";
        ctx.fillText(e + "px", x - 14, H - 10);
      });

      // Linear curve
      ctx.strokeStyle = "#94a3b8";
      ctx.lineWidth = 2;
      ctx.setLineDash([6, 4]);
      ctx.beginPath();
      for (let e = -60; e <= 60; e += 1) {
        let u = kp * e;
        if (Math.abs(u) < dead) u = 0;
        u = clamp(u, -160, 160);
        const px = xToPx(e), py = yToPx(u);
        if (e === -60) ctx.moveTo(px, py); else ctx.lineTo(px, py);
      }
      ctx.stroke();
      ctx.setLineDash([]);

      // Nonlinear curve
      ctx.strokeStyle = "#1d4ed8";
      ctx.lineWidth = 2.6;
      ctx.beginPath();
      for (let e = -60; e <= 60; e += 1) {
        let u = kp * e + kp2 * e * Math.abs(e);
        if (Math.abs(u) < dead) u = 0;
        u = clamp(u, -160, 160);
        const px = xToPx(e), py = yToPx(u);
        if (e === -60) ctx.moveTo(px, py); else ctx.lineTo(px, py);
      }
      ctx.stroke();

      // Probe marker
      let uLin = kp * errProbe; if (Math.abs(uLin) < dead) uLin = 0; uLin = clamp(uLin, -160, 160);
      let uNl = kp * errProbe + kp2 * errProbe * Math.abs(errProbe); if (Math.abs(uNl) < dead) uNl = 0; uNl = clamp(uNl, -160, 160);
      const px = xToPx(errProbe);
      ctx.strokeStyle = "#b45309"; ctx.lineWidth = 1.2;
      ctx.beginPath(); ctx.moveTo(px, pad.t); ctx.lineTo(px, pad.t + ph); ctx.stroke();
      ctx.fillStyle = "#1d4ed8";
      ctx.beginPath(); ctx.arc(px, yToPx(uNl), 5, 0, Math.PI * 2); ctx.fill();
      ctx.fillStyle = "#64748b";
      ctx.beginPath(); ctx.arc(px, yToPx(uLin), 4, 0, Math.PI * 2); ctx.fill();

      // Legend
      ctx.fillStyle = "#1d4ed8"; ctx.fillText("实线: 非线性 (Kp*e + Kp2*e|e|)", pad.l + 10, pad.t + 16);
      ctx.fillStyle = "#64748b"; ctx.fillText("虚线: 纯线性 (Kp*e)", pad.l + 240, pad.t + 16);
      ctx.fillStyle = "#be123c"; ctx.fillText("浅红区: ±160 舵机限幅饱和", pad.l + 420, pad.t + 16);

      const pulseNl = 1600 - Math.round(uNl);
      const pulseLin = 1600 - Math.round(uLin);
      readout.textContent = `当前探测 e=${errProbe >= 0 ? "+" : ""}${errProbe}px | 线性 u=${uLin.toFixed(2)} (pulse=${pulseLin}) | 非线性 u=${uNl.toFixed(2)} (pulse=${pulseNl}) | 增益差 ${(uNl - uLin).toFixed(2)}`;
    }

    [kpEl, kp2El, deadEl, errEl].forEach((el) => el.addEventListener("input", draw));
    draw();
  }

  function initLpfDemo(container) {
    container.innerHTML = wrapDemoCard(
      "demo-lpf",
      "演示 1B：一阶低通滤波 vs 含噪阶跃信号",
      "指数平滑公式 y[k] = (1 - α) * y[k-1] + α * x[k]",
      "合成含高频抖动的阶跃激励序列，演示平滑系数 α 对降噪幅度与相位滞后的权衡；非实车原始采样波形。",
      `
        <div class="demo-controls">
          <button type="button" class="btn btn-xs" id="lpf-p-d">舵机 D 滤波 (α=0.25)</button>
          <button type="button" class="btn btn-xs" id="lpf-p-enc">编码器轮速滤波 (α=0.35)</button>
          <label>α: <input id="lpf-alpha" type="range" min="0.05" max="0.95" step="0.05" value="0.25" /> <span id="lpf-alpha-v">0.25</span></label>
          <label>噪声幅度: <input id="lpf-noise" type="range" min="0" max="35" step="1" value="18" /> <span id="lpf-noise-v">18</span></label>
        </div>
        <canvas id="lpf-canvas" class="demo-canvas" width="900" height="220"></canvas>
        <div id="lpf-readout" class="demo-readout"></div>
      `
    );
    const alphaEl = container.querySelector("#lpf-alpha");
    const noiseEl = container.querySelector("#lpf-noise");
    const canvas = container.querySelector("#lpf-canvas");
    const readout = container.querySelector("#lpf-readout");
    const ctx = canvas.getContext("2d");

    // Deterministic pseudo-noise sequence
    const baseNoise = [];
    for (let i = 0; i < 60; i++) {
      baseNoise.push(Math.sin(i * 1.9) * 0.65 + Math.cos(i * 2.8) * 0.35);
    }

    function draw() {
      const alpha = parseFloat(alphaEl.value);
      const amp = parseFloat(noiseEl.value);
      container.querySelector("#lpf-alpha-v").textContent = alpha.toFixed(2);
      container.querySelector("#lpf-noise-v").textContent = amp.toFixed(0);

      const raw = [], filt = [], ideal = [];
      let y = 0;
      for (let i = 0; i < 60; i++) {
        const clean = i < 12 ? 0 : 100;
        const x = clean + baseNoise[i] * amp;
        y = i === 0 ? alpha * x : (1 - alpha) * y + alpha * x;
        ideal.push(clean); raw.push(x); filt.push(y);
      }

      const W = canvas.width, H = canvas.height;
      ctx.clearRect(0, 0, W, H);
      const pad = { l: 48, r: 20, t: 18, b: 28 };
      const pw = W - pad.l - pad.r, ph = H - pad.t - pad.b;
      const xToPx = (i) => pad.l + (i / 59) * pw;
      const yToPx = (v) => pad.t + ((140 - v) / 175) * ph;

      ctx.strokeStyle = "#e2e8f0";
      [0, 50, 100].forEach((v) => {
        const py = yToPx(v);
        ctx.beginPath(); ctx.moveTo(pad.l, py); ctx.lineTo(pad.l + pw, py); ctx.stroke();
        ctx.fillStyle = "#64748b"; ctx.font = "11px monospace"; ctx.fillText(String(v), 12, py + 4);
      });

      // Raw
      ctx.strokeStyle = "#94a3b8"; ctx.lineWidth = 1.6; ctx.beginPath();
      raw.forEach((v, i) => i === 0 ? ctx.moveTo(xToPx(i), yToPx(v)) : ctx.lineTo(xToPx(i), yToPx(v)));
      ctx.stroke();

      // Filtered
      ctx.strokeStyle = "#047857"; ctx.lineWidth = 2.6; ctx.beginPath();
      filt.forEach((v, i) => i === 0 ? ctx.moveTo(xToPx(i), yToPx(v)) : ctx.lineTo(xToPx(i), yToPx(v)));
      ctx.stroke();

      ctx.fillStyle = "#64748b"; ctx.fillText("灰线: 含噪原始观测", pad.l + 8, pad.t + 14);
      ctx.fillStyle = "#047857"; ctx.fillText("绿线: 低通滤波输出", pad.l + 170, pad.t + 14);

      const lagSamples = Math.max(0, filt.findIndex((v, i) => i >= 12 && v >= 63.2) - 12);
      let steadyVar = 0;
      for (let i = 35; i < 60; i++) steadyVar += Math.abs(filt[i] - 100);
      readout.textContent = `α=${alpha.toFixed(2)} | 63.2% 上升滞后 ≈ ${lagSamples} 拍 | 稳态平均绝对波动 ≈ ${(steadyVar / 25).toFixed(2)}（α 越小越稳但相位滞后越大）`;
    }

    container.querySelector("#lpf-p-d").addEventListener("click", () => { alphaEl.value = "0.25"; draw(); });
    container.querySelector("#lpf-p-enc").addEventListener("click", () => { alphaEl.value = "0.35"; draw(); });
    alphaEl.addEventListener("input", draw);
    noiseEl.addEventListener("input", draw);
    draw();
  }

  function initFfPiDemo(container) {
    container.innerHTML = wrapDemoCard(
      "demo-ff-pi",
      "演示 2A：前馈 + PI 与抗积分饱和阶跃响应仿真",
      "对照纯 PI、加前馈（u0=650, kv=6.2, ka=0.25）以及关闭/开启四层抗积分饱和的响应区别",
      "使用简化一阶惯性电机被控对象（τ=0.14s，静摩擦等价 650 PWM，200 Hz 步长）教学演示控制律特性；非实车整车系统辨识数据。",
      `
        <div class="demo-controls">
          <label>目标速度 r: <input id="ff-target" type="range" min="300" max="650" step="10" value="650" /> <span id="ff-target-v">650</span></label>
          <label>Kp: <input id="ff-kp" type="range" min="2" max="16" step="0.5" value="8" /> <span id="ff-kp-v">8.0</span></label>
          <label>Ki: <input id="ff-ki" type="range" min="0" max="30" step="1" value="15" /> <span id="ff-ki-v">15</span></label>
          <label><input id="ff-on" type="checkbox" checked /> 启用前馈 (650+6.2r)</label>
          <label><input id="ff-fade" type="checkbox" checked /> 启用超速前馈淡出</label>
          <label><input id="ff-aw" type="checkbox" checked /> 启用抗饱和与积分分离</label>
        </div>
        <canvas id="ff-canvas" class="demo-canvas" width="900" height="250"></canvas>
        <div id="ff-readout" class="demo-readout"></div>
      `
    );

    const targetEl = container.querySelector("#ff-target");
    const kpEl = container.querySelector("#ff-kp");
    const kiEl = container.querySelector("#ff-ki");
    const ffOnEl = container.querySelector("#ff-on");
    const fadeEl = container.querySelector("#ff-fade");
    const awOnEl = container.querySelector("#ff-aw");
    const canvas = container.querySelector("#ff-canvas");
    const readout = container.querySelector("#ff-readout");
    const ctx = canvas.getContext("2d");

    function draw() {
      const target = parseFloat(targetEl.value);
      const kp = parseFloat(kpEl.value);
      const ki = parseFloat(kiEl.value);
      const ffOn = ffOnEl.checked;
      const awOn = awOnEl.checked;
      container.querySelector("#ff-target-v").textContent = String(target);
      container.querySelector("#ff-kp-v").textContent = kp.toFixed(1);
      container.querySelector("#ff-ki-v").textContent = String(ki);

      // Simulate 1.2s = 240 ticks at dt=0.005s
      const dt = 0.005, N = 240, cap = 8500;
      let v = 0, integral = 0, prevTarget = 0;
      const vs = [], pwms = [];
      for (let k = 0; k < N; k++) {
        const r = k < 10 ? 0 : target;
        const dtarget = clamp((r - prevTarget) / dt, -2000, 2000);
        prevTarget = r;
        const overspeed = v - r;
        const err = r - v;
        let uff = 0;
        if (ffOn && r > 10) {
          const rawFf = 650 + 6.2 * r + 0.25 * dtarget;
          const scale = (fadeEl.checked && overspeed > 8) ? clamp(1 - (overspeed - 8) / 28, 0, 1) : 1;
          uff = rawFf > 0 ? rawFf * scale : rawFf;
        }
        const p = kp * err;
        const kiEff = (awOn && err < -15) ? ki * 2.5 : ki;
        const preClamp = uff + p + ki * integral;
        if (ki > 0) {
          if (awOn) {
            const satHigh = preClamp >= cap && err > 0;
            const satLow = preClamp <= 0 && err < 0;
            const sepFreeze = ffOn && err > 45;
            if (!satHigh && !satLow && !sepFreeze) integral += (kiEff / ki) * err * dt;
            const maxI = 1500 / ki;
            integral = clamp(integral, -maxI, maxI);
            if (overspeed > 28 && integral > 0) integral = 0;
          } else {
            integral += err * dt;
          }
        }
        const pwm = clamp(uff + p + ki * integral, 0, cap);
        // Simplified plant: dv/dt = ((pwm - 650) / 6.2 - v) / 0.14
        const driveEq = Math.max(0, pwm - 650) / 6.2;
        v += ((driveEq - v) / 0.14) * dt;
        vs.push(v); pwms.push(pwm);
      }

      const W = canvas.width, H = canvas.height;
      ctx.clearRect(0, 0, W, H);
      const pad = { l: 52, r: 22, t: 20, b: 28 };
      const pw = W - pad.l - pad.r, ph = H - pad.t - pad.b;
      const xToPx = (k) => pad.l + (k / (N - 1)) * pw;
      const yToPx = (spd) => pad.t + ((800 - spd) / 800) * ph;

      ctx.strokeStyle = "#e2e8f0";
      [0, 200, 400, 600, 700].forEach((s) => {
        const y = yToPx(s);
        ctx.beginPath(); ctx.moveTo(pad.l, y); ctx.lineTo(pad.l + pw, y); ctx.stroke();
        ctx.fillStyle = "#64748b"; ctx.font = "11px monospace"; ctx.fillText(String(s), 12, y + 4);
      });

      // Target ref
      ctx.strokeStyle = "#94a3b8"; ctx.setLineDash([5, 4]); ctx.beginPath();
      for (let k = 0; k < N; k++) {
        const py = yToPx(k < 10 ? 0 : target);
        if (k === 0) ctx.moveTo(xToPx(k), py); else ctx.lineTo(xToPx(k), py);
      }
      ctx.stroke(); ctx.setLineDash([]);

      // PWM saturation shading
      ctx.fillStyle = "rgba(190, 18, 60, 0.10)";
      for (let k = 0; k < N; k++) {
        if (pwms[k] >= cap - 1) ctx.fillRect(xToPx(k), pad.t, pw / N + 1, ph);
      }

      // Speed curve
      ctx.strokeStyle = "#1d4ed8"; ctx.lineWidth = 2.6; ctx.beginPath();
      vs.forEach((s, k) => k === 0 ? ctx.moveTo(xToPx(k), yToPx(s)) : ctx.lineTo(xToPx(k), yToPx(s)));
      ctx.stroke();

      ctx.fillStyle = "#1d4ed8"; ctx.fillText("蓝线: 仿真轮速", pad.l + 10, pad.t + 14);
      ctx.fillStyle = "#64748b"; ctx.fillText("虚线: 目标速度", pad.l + 130, pad.t + 14);
      ctx.fillStyle = "#be123c"; ctx.fillText("红底区: PWM 8500 触顶饱和", pad.l + 250, pad.t + 14);

      const maxV = Math.max(...vs);
      const overshoot = target > 0 ? Math.max(0, ((maxV - target) / target) * 100) : 0;
      const t90 = vs.findIndex((s, k) => k >= 10 && s >= 0.9 * target);
      const riseMs = t90 >= 10 ? (t90 - 10) * 5 : ">1150";
      const satTicks = pwms.filter((p) => p >= cap - 1).length;
      readout.textContent = `90% 上升时间 ≈ ${riseMs} ms | 超调量 = ${overshoot.toFixed(1)}% (峰值 ${maxV.toFixed(1)}) | 饱和拍数 = ${satTicks} 拍 | 末拍稳态误差 = ${(target - vs[N - 1]).toFixed(2)}`;
    }

    [targetEl, kpEl, kiEl, ffOnEl, fadeEl, awOnEl].forEach((el) => el.addEventListener("input", draw));
    draw();
  }

  function initBlockDiagram(container) {
    const details = {
      ff: {
        title: "前馈支路 (control.cpp:613-620)",
        text: "u_ff_raw = 650 + 6.2*r + 0.25*clamp(dr/dt, -2000, 2000)。若实际超速 overspeed > 8，按 s_ff = clamp(1 - (overspeed-8)/28, 0, 1) 线性淡出，防止入弯减目标时前馈继续往前推。"
      },
      pi: {
        title: "PI 与四层抗饱和 (control.cpp:621-640)",
        text: "P=8*e，I 经饱和冻结、e>45 积分分离、±1500 硬限幅、e<-15 时 2.5 倍退减、overspeed>28 清零正积分后叠加。"
      },
      brake: {
        title: "入弯反刹分支 (control.cpp:593-610, 697)",
        text: "仅当允许弯刹（大打角/障碍/终点进场，不含纯远弯前瞻）且 overspeed>36、v>60 时触发 -(overspeed-36)*11.5，P1C 650 上限 2400。"
      },
      enc: {
        title: "编码器滤波反馈 (encoder_driver.cpp:68-102)",
        text: "读取脉冲周期寄存器计算 raw speed，经 0.35/0.65 指数滤波送回控制闭环；停滞 >=16 拍归零且保持 valid=1，读取失败判 invalid 急停。"
      }
    };

    container.innerHTML = wrapDemoCard(
      "demo-block",
      "演示 2B：前馈 + 反馈控制框图（点击模块查看源码逻辑）",
      "展示前馈支路、PI 抗饱和、超速反刹切换与编码器反馈路径的实时协作关系",
      "框图对应 ComputeClosedWheelPwm（control.cpp:553-652）控制流结构。",
      `
        <div style="overflow-x:auto;">
          <svg viewBox="0 0 880 210" style="width:100%;min-width:660px;height:auto;display:block;background:#f8fafc;border:1px solid #e2e8f0;border-radius:6px;">
            <defs>
              <marker id="arr" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="6" markerHeight="6" orient="auto-start-reverse">
                <path d="M 0 1 L 10 5 L 0 9 z" fill="#475569"/>
              </marker>
            </defs>
            <text x="20" y="95" font-size="13" font-weight="700" fill="#0f172a">目标 r</text>
            <line x1="65" y1="90" x2="115" y2="90" stroke="#475569" stroke-width="2" marker-end="url(#arr)"/>
            <circle cx="132" cy="90" r="14" fill="#fff" stroke="#475569" stroke-width="2"/>
            <text x="128" y="95" font-size="14" font-weight="700">+</text>
            <text x="128" y="122" font-size="13" font-weight="700">-</text>

            <path d="M 90 90 L 90 34 L 220 34" fill="none" stroke="#1d4ed8" stroke-width="2" marker-end="url(#arr)"/>
            <g class="blk-node" data-k="ff" style="cursor:pointer;">
              <rect x="225" y="12" width="210" height="44" rx="6" fill="#eff6ff" stroke="#1d4ed8" stroke-width="1.8"/>
              <text x="240" y="31" font-size="12" font-weight="700" fill="#1e3a8a">前馈 u_ff (650+6.2r+0.25r')</text>
              <text x="240" y="47" font-size="11" fill="#475569">超速 8~36 线性淡出 · 点击查看</text>
            </g>
            <path d="M 435 34 L 540 34 L 540 74" fill="none" stroke="#1d4ed8" stroke-width="2" marker-end="url(#arr)"/>

            <line x1="146" y1="90" x2="220" y2="90" stroke="#475569" stroke-width="2" marker-end="url(#arr)"/>
            <g class="blk-node" data-k="pi" style="cursor:pointer;">
              <rect x="225" y="68" width="210" height="46" rx="6" fill="#ecfdf5" stroke="#047857" stroke-width="1.8"/>
              <text x="240" y="88" font-size="12" font-weight="700" fill="#065f46">位置式 PI (Kp=8, Ki=15)</text>
              <text x="240" y="104" font-size="11" fill="#475569">条件钳位 / e>45分离 / ±1500 · 点击</text>
            </g>
            <line x1="435" y1="90" x2="522" y2="90" stroke="#047857" stroke-width="2" marker-end="url(#arr)"/>

            <circle cx="540" cy="90" r="14" fill="#fff" stroke="#475569" stroke-width="2"/>
            <text x="535" y="95" font-size="15" font-weight="700">+</text>

            <g class="blk-node" data-k="brake" style="cursor:pointer;">
              <rect x="590" y="65" width="160" height="50" rx="6" fill="#fff1f2" stroke="#be123c" stroke-width="1.8"/>
              <text x="602" y="85" font-size="12" font-weight="700" fill="#881337">限幅 / 弯道反刹切换</text>
              <text x="602" y="102" font-size="11" fill="#475569">[0,8500] 或 -2400 · 点击</text>
            </g>
            <line x1="554" y1="90" x2="586" y2="90" stroke="#475569" stroke-width="2" marker-end="url(#arr)"/>
            <line x1="750" y1="90" x2="808" y2="90" stroke="#475569" stroke-width="2" marker-end="url(#arr)"/>
            <text x="815" y="94" font-size="12" font-weight="700" fill="#0f172a">PWM</text>

            <path d="M 790 90 L 790 172 L 505 172" fill="none" stroke="#475569" stroke-width="2" marker-end="url(#arr)"/>
            <g class="blk-node" data-k="enc" style="cursor:pointer;">
              <rect x="275" y="150" width="225" height="44" rx="6" fill="#f1f5f9" stroke="#64748b" stroke-width="1.8"/>
              <text x="290" y="169" font-size="12" font-weight="700" fill="#0f172a">编码器采样 + 0.35/0.65 LPF</text>
              <text x="290" y="185" font-size="11" fill="#475569">停滞16拍归零 / 读错故障急停 · 点击</text>
            </g>
            <path d="M 275 172 L 132 172 L 132 108" fill="none" stroke="#475569" stroke-width="2" marker-end="url(#arr)"/>
          </svg>
        </div>
        <div id="blk-readout" class="demo-readout">点击上方任意绿色/蓝色/红色模块，查看对应控制支路的精确源码公式与边界。</div>
      `
    );
    const out = container.querySelector("#blk-readout");
    container.querySelectorAll(".blk-node").forEach((n) => {
      n.addEventListener("click", () => {
        const d = details[n.getAttribute("data-k")];
        if (d) out.textContent = `${d.title}：${d.text}`;
      });
    });
  }

  function initDiffDemo(container) {
    container.innerHTML = wrapDemoCard(
      "demo-diff",
      "演示 2C：左右轮电子差速、远近弯道减速与 700 上限裁切",
      "严格运行 Control_MotorBySpeed（control.cpp:662-696）精确计算公式",
      "静态算例映射（假定当前基准档位 PRESET=650，curve_slow_k=0.47，diff_k=0.20，steer_deadband=0.20）。",
      `
        <div class="demo-controls">
          <label>归一化打角 s: <input id="diff-s" type="range" min="-1" max="1" step="0.05" value="0.60" /> <span id="diff-s-v">+0.60</span></label>
          <label>远端偏差 far_err (px): <input id="diff-far" type="range" min="0" max="80" step="1" value="0" /> <span id="diff-far-v">0</span></label>
          <label><input id="diff-cor" type="checkbox" /> 直线走廊激活</label>
          <label><input id="diff-fin" type="checkbox" /> 终点进场 (限320)</label>
        </div>
        <canvas id="diff-canvas" class="demo-canvas" width="900" height="205"></canvas>
        <div id="diff-readout" class="demo-readout"></div>
      `
    );

    const sEl = container.querySelector("#diff-s");
    const farEl = container.querySelector("#diff-far");
    const corEl = container.querySelector("#diff-cor");
    const finEl = container.querySelector("#diff-fin");
    const canvas = container.querySelector("#diff-canvas");
    const readout = container.querySelector("#diff-readout");
    const ctx = canvas.getContext("2d");

    function draw() {
      const steer = parseFloat(sEl.value);
      let farErr = parseFloat(farEl.value);
      const corridor = corEl.checked;
      const finish = finEl.checked;
      container.querySelector("#diff-s-v").textContent = (steer >= 0 ? "+" : "") + steer.toFixed(2);
      container.querySelector("#diff-far-v").textContent = String(farErr);

      const absSteer = Math.abs(steer), dead = 0.20;
      let effCurve = absSteer <= dead ? 0 : (absSteer - dead) / (1 - dead);
      if (corridor && !finish) {
        effCurve = 0;
        farErr = 0; // image.cpp:3085 clears far_curve_error when corridor is active
      }
      const farSteer = farErr > 26 ? clamp((farErr - 26) / 44, 0, 0.75) : 0;
      const effSpeedSteer = Math.max(effCurve, farSteer);
      const curveScale = clamp(1 - 0.47 * effSpeedSteer, 0.35, 1.0);
      let vDes = 650 * curveScale;
      if (finish) vDes = Math.min(vDes, 320);
      const diff = clamp(0.20 * steer, -0.30, 0.30);
      const tgtL = clamp(vDes * (1 + diff), 0, 700);
      const tgtR = clamp(vDes * (1 - diff), 0, 700);
      const brakeAllowed = !(effCurve <= 0 && !finish);

      const W = canvas.width, H = canvas.height;
      ctx.clearRect(0, 0, W, H);

      // Left: top-down car schematic
      const cx = 180, cy = 104;
      ctx.strokeStyle = "#334155"; ctx.lineWidth = 2;
      ctx.fillStyle = "#f1f5f9";
      ctx.fillRect(cx - 46, cy - 64, 92, 128);
      ctx.strokeRect(cx - 46, cy - 64, 92, 128);

      // Front wheels angled
      const angle = steer * 0.45;
      [-48, 48].forEach((dx) => {
        ctx.save();
        ctx.translate(cx + dx, cy - 40);
        ctx.rotate(angle);
        ctx.fillStyle = "#1e293b";
        ctx.fillRect(-6, -14, 12, 28);
        ctx.restore();
      });

      // Rear wheels & velocity bars
      const drawWheelVec = (wx, val, color) => {
        ctx.fillStyle = "#0f172a";
        ctx.fillRect(wx - 7, cy + 28, 14, 30);
        const len = (val / 700) * 90;
        ctx.fillStyle = color;
        ctx.fillRect(wx - 4, cy + 26 - len, 8, len);
      };
      drawWheelVec(cx - 52, tgtL, "#1d4ed8");
      drawWheelVec(cx + 52, tgtR, "#047857");
      ctx.fillStyle = "#0f172a"; ctx.font = "12px monospace";
      ctx.fillText(`L: ${tgtL.toFixed(1)}`, cx - 105, cy + 82);
      ctx.fillText(`R: ${tgtR.toFixed(1)}`, cx + 32, cy + 82);
      ctx.fillStyle = "#475569";
      ctx.fillText(steer > 0.05 ? "右转 (左外轮加速)" : (steer < -0.05 ? "左转 (右外轮加速)" : "直行"), cx - 44, cy + 8);

      // Right: horizontal bars comparing speeds
      const bx = 360, bw = 490;
      const bars = [
        { name: "基础档位 650", val: 650, col: "#94a3b8" },
        { name: "弯减后目标 v_des", val: vDes, col: "#b45309" },
        { name: "左轮目标 target_L (上限700)", val: tgtL, col: "#1d4ed8" },
        { name: "右轮目标 target_R (上限700)", val: tgtR, col: "#047857" }
      ];
      bars.forEach((b, idx) => {
        const y = 28 + idx * 42;
        ctx.fillStyle = "#334155"; ctx.font = "12px sans-serif";
        ctx.fillText(b.name, bx, y);
        ctx.fillStyle = "#e2e8f0"; ctx.fillRect(bx, y + 6, bw, 16);
        ctx.fillStyle = b.col; ctx.fillRect(bx, y + 6, (b.val / 700) * bw, 16);
        ctx.fillStyle = "#0f172a"; ctx.font = "11px monospace";
        ctx.fillText(b.val.toFixed(2), bx + bw + 8, y + 18);
      });

      readout.textContent = `eff_curve=${effCurve.toFixed(3)} | far_steer=${farSteer.toFixed(3)} | scale=${curveScale.toFixed(3)} | v_des=${vDes.toFixed(2)} | diff=${(diff*100).toFixed(1)}% | target_L=${tgtL.toFixed(2)}, target_R=${tgtR.toFixed(2)} | 允许弯道反刹=${brakeAllowed ? "是" : "否(直道/走廊豁免)"}`;
    }

    [sEl, farEl, corEl, finEl].forEach((el) => el.addEventListener("input", draw));
    draw();
  }

  function initCorridorDemo(container) {
    container.innerHTML = wrapDemoCard(
      "demo-corridor",
      "演示 4：小 S 弯 25 斜率可行域直线走廊几何交互",
      "合成边界上的几何教学演示，复现候选直线区间求交的核心计算",
      "它使用合成赛道输入，省略生产代码的场景门控、边界有效性检查、滞回评分及两帧接管状态；不是实车控制器的实时副本。",
      `
        <div class="demo-controls">
          <label>场景选择:
            <select id="cor-scene">
              <option value="scurve" selected>小 S 弯（可安全斜穿）</option>
              <option value="offset">偏心微弯（中心偏移拉回）</option>
              <option value="sharp">可行域不足的合成场景</option>
            </select>
          </label>
          <label>S 弯摆幅 (px): <input id="cor-amp" type="range" min="4" max="38" step="1" value="18" /> <span id="cor-amp-v">18</span></label>
          <label>观察单条斜率 b: <input id="cor-bi" type="range" min="-12" max="12" step="1" value="0" /> <span id="cor-bi-v">自动选优</span></label>
          <button type="button" class="btn btn-xs" id="cor-auto-btn">恢复自动最优斜率</button>
        </div>
        <canvas id="cor-canvas" class="demo-canvas" width="900" height="310"></canvas>
        <div id="cor-readout" class="demo-readout"></div>
      `
    );

    const sceneEl = container.querySelector("#cor-scene");
    const ampEl = container.querySelector("#cor-amp");
    const biEl = container.querySelector("#cor-bi");
    const canvas = container.querySelector("#cor-canvas");
    const readout = container.querySelector("#cor-readout");
    const ctx = canvas.getContext("2d");
    let autoSlope = true;

    function buildRows(scene, amp) {
      const rows = [];
      for (let r = 0; r <= 80; r++) {
        const halfW = 54 - 0.34 * r;
        let mid = 80;
        if (scene === "scurve") {
          mid = 80 + amp * Math.sin((r / 76) * Math.PI * 1.9);
        } else if (scene === "offset") {
          mid = 94 - 0.25 * r + amp * 0.45 * Math.sin((r / 70) * Math.PI * 1.6);
        } else {
          mid = r < 34 ? 80 + amp * 0.35 : 80 + amp * 0.35 + (r - 34) * 1.65;
        }
        const l = Math.round(clamp(mid - halfW, 0, 155));
        const rr = Math.round(clamp(mid + halfW, l + 10, 159));
        rows.push({ row: r, l, r: rr, mid: 0.5 * (l + rr) });
      }
      return rows;
    }

    function solveCorridor(allRows) {
      const cRows = [];
      for (const p of allRows) {
        if (p.row < 6 || p.row > 76) continue;
        const lObs = p.l > 2, rObs = p.r < 157;
        if (!lObs && !rObs) continue;
        const estW = (lObs && rObs) ? (p.r - p.l) : clamp(Math.round(115 - 0.9 * p.row), 36, 130);
        const margin = p.row <= 50 ? Math.max(5.0, 0.16 * estW) : Math.max(3.0, 0.11 * estW);
        cRows.push({ row: p.row, l: p.l, r: p.r, lObs, rObs, margin });
      }

      let bestScore = -1e9, best = null;
      const results = [];
      for (let bi = -12; bi <= 12; bi++) {
        const b = bi * 0.04;
        let lo = 0, hi = 159;
        for (const c of cRows) {
          const t = c.row - 40;
          if (c.lObs) lo = Math.max(lo, c.l + c.margin - b * t);
          if (c.rObs) hi = Math.min(hi, c.r - c.margin - b * t);
          if (lo > hi) break;
        }
        if (lo > hi) { results.push({ bi, b, feasible: false }); continue; }
        const clr = 0.5 * (hi - lo), aPick = 0.5 * (lo + hi);
        const xNear = aPick - 34 * b;
        const reachOk = !(xNear < 25 || xNear > 135 || aPick < 45 || aPick > 115);
        const safeOk = reachOk && clr >= 2.0;
        const score = clr - 6.0 * Math.abs(b) - 0.08 * Math.abs(aPick - 80);
        const item = { bi, b, lo, hi, clr, aPick, xNear, feasible: true, safeOk, score };
        results.push(item);
        if (safeOk && score > bestScore) { bestScore = score; best = item; }
      }
      return { cRows, results, best };
    }

    function draw() {
      const scene = sceneEl.value;
      const amp = parseFloat(ampEl.value);
      const biManual = parseInt(biEl.value, 10);
      container.querySelector("#cor-amp-v").textContent = String(amp);
      container.querySelector("#cor-bi-v").textContent = autoSlope ? "自动最优" : (biManual * 0.04).toFixed(2);

      const allRows = buildRows(scene, amp);
      const solved = solveCorridor(allRows);

      // Compute standard weighted center 0..50
      let wSum = 0, wTot = 0;
      for (const p of allRows) {
        if (p.row <= 50) { wSum += (p.row + 1) * p.mid; wTot += (p.row + 1); }
      }
      const rawCenter = wSum / wTot;

      const W = canvas.width, H = canvas.height;
      ctx.clearRect(0, 0, W, H);

      // Left plot: 160x97 image space (flipped row=0 at bottom)
      const ox = 46, oy = 18, sx = 3.1, sy = 2.75; // 160*3.1=496, 97*2.75=266.75
      ctx.fillStyle = "#0f172a";
      ctx.fillRect(ox, oy, 160 * sx, 97 * sy);
      const px = (col) => ox + col * sx;
      const py = (row) => oy + (96 - row) * sy;

      // White road fill
      ctx.fillStyle = "#f8fafc";
      ctx.beginPath();
      allRows.forEach((p, idx) => idx === 0 ? ctx.moveTo(px(p.l), py(p.row)) : ctx.lineTo(px(p.l), py(p.row)));
      for (let i = allRows.length - 1; i >= 0; i--) ctx.lineTo(px(allRows[i].r), py(allRows[i].row));
      ctx.closePath(); ctx.fill();

      // Margin lines (row 6..76)
      ctx.strokeStyle = "#f59e0b"; ctx.lineWidth = 1.5; ctx.setLineDash([4, 3]);
      ctx.beginPath();
      solved.cRows.forEach((c, i) => i === 0 ? ctx.moveTo(px(c.l + c.margin), py(c.row)) : ctx.lineTo(px(c.l + c.margin), py(c.row)));
      ctx.stroke();
      ctx.beginPath();
      solved.cRows.forEach((c, i) => i === 0 ? ctx.moveTo(px(c.r - c.margin), py(c.row)) : ctx.lineTo(px(c.r - c.margin), py(c.row)));
      ctx.stroke();
      ctx.setLineDash([]);

      // Row-wise raw midpoints
      ctx.strokeStyle = "#94a3b8"; ctx.lineWidth = 1.8; ctx.beginPath();
      allRows.forEach((p, i) => i === 0 ? ctx.moveTo(px(p.mid), py(p.row)) : ctx.lineTo(px(p.mid), py(p.row)));
      ctx.stroke();

      // Reference row r0=40 and center col=80
      ctx.strokeStyle = "rgba(100,116,139,0.45)"; ctx.lineWidth = 1;
      ctx.beginPath(); ctx.moveTo(px(80), oy); ctx.lineTo(px(80), oy + 97 * sy); ctx.stroke();
      ctx.beginPath(); ctx.moveTo(ox, py(40)); ctx.lineTo(ox + 160 * sx, py(40)); ctx.stroke();

      // Chosen slope or manual slope
      const shown = autoSlope ? solved.best : solved.results.find((r) => r.bi === biManual);
      if (shown && shown.feasible) {
        // Shaded feasible bundle [lo, hi]
        ctx.fillStyle = shown.safeOk ? "rgba(29, 78, 216, 0.16)" : "rgba(190, 18, 60, 0.15)";
        ctx.beginPath();
        ctx.moveTo(px(shown.lo + shown.b * (6 - 40)), py(6));
        ctx.lineTo(px(shown.lo + shown.b * (76 - 40)), py(76));
        ctx.lineTo(px(shown.hi + shown.b * (76 - 40)), py(76));
        ctx.lineTo(px(shown.hi + shown.b * (6 - 40)), py(6));
        ctx.closePath(); ctx.fill();

        // Centerline
        ctx.strokeStyle = shown.safeOk ? "#1d4ed8" : "#be123c";
        ctx.lineWidth = 3;
        ctx.beginPath();
        ctx.moveTo(px(shown.aPick + shown.b * (6 - 40)), py(6));
        ctx.lineTo(px(shown.aPick + shown.b * (76 - 40)), py(76));
        ctx.stroke();
      }

      // Right panel: 25 slopes clearance bar chart
      const rx = 575, ry = 28, rw = 295;
      ctx.fillStyle = "#0f172a"; ctx.font = "bold 12px sans-serif";
      ctx.fillText("25 组候选斜率净空 clr (px)", rx, ry - 8);
      solved.results.forEach((r, idx) => {
        const y = ry + idx * 10.5;
        ctx.fillStyle = "#475569"; ctx.font = "10px monospace";
        if (idx % 3 === 0) ctx.fillText(r.b.toFixed(2), rx, y + 7);
        const bx = rx + 42, maxW = rw - 52;
        ctx.fillStyle = "#f1f5f9"; ctx.fillRect(bx, y, maxW, 7);
        if (r.feasible) {
          const isBest = solved.best && solved.best.bi === r.bi;
          ctx.fillStyle = isBest ? "#1d4ed8" : (r.safeOk ? "#10b981" : "#f43f5e");
          ctx.fillRect(bx, y, clamp((r.clr / 20) * maxW, 2, maxW), 7);
        }
      });

      if (shown && shown.safeOk) {
        readout.textContent = `${autoSlope ? "自动候选" : "手动斜率候选"}满足演示约束 | 原加权中心=${rawCenter.toFixed(2)} -> 候选截距=${shown.aPick.toFixed(2)} | b=${shown.b.toFixed(2)} | 半宽净空=${shown.clr.toFixed(2)} px。生产算法另有状态门控；本图不代表实车安全结果。`;
      } else {
        readout.textContent = `${autoSlope ? "合成输入" : "所选斜率"}未满足演示约束 -> 普通加权中心=${rawCenter.toFixed(2)}。此几何结果不代表急弯识别或实车安全保证。`;
      }
    }

    sceneEl.addEventListener("change", () => { autoSlope = true; draw(); });
    ampEl.addEventListener("input", draw);
    biEl.addEventListener("input", () => { autoSlope = false; draw(); });
    container.querySelector("#cor-auto-btn").addEventListener("click", () => { autoSlope = true; draw(); });
    draw();
  }

  function initTripleBufDemo(container) {
    container.innerHTML = wrapDemoCard(
      "demo-triple-buf",
      "演示 5A：LatestSnapshot<T> 三缓冲原子交换步进器",
      "直观演示 slots_[3]、back_、middle_(dirty bit) 与 front_ 如何在读端零互斥锁下交换完整快照",
      "假设写端已有外部互斥锁串行化（如 g_vision_writer_mutex），读端仅单线程（5ms 控制线程）执行。",
      `
        <div class="demo-controls">
          <button type="button" class="btn btn-primary btn-xs" id="tb-pub">视觉写端 Publish 新帧</button>
          <button type="button" class="btn btn-xs" id="tb-read">控制读端 Read()</button>
          <button type="button" class="btn btn-xs" id="tb-auto">运行 12 步 (52FPS vs 200Hz)</button>
          <button type="button" class="btn btn-xs" id="tb-reset">重置初始态</button>
        </div>
        <canvas id="tb-canvas" class="demo-canvas" width="900" height="205"></canvas>
        <div id="tb-readout" class="demo-readout"></div>
      `
    );

    const canvas = container.querySelector("#tb-canvas");
    const readout = container.querySelector("#tb-readout");
    const ctx = canvas.getContext("2d");

    let state = {};
    function reset() {
      state = {
        slots: [{ seq: 0, center: 80.0 }, { seq: 0, center: 80.0 }, { seq: 0, center: 80.0 }],
        back: 2, middle: 1, dirty: false, front: 0, nextSeq: 1,
        lastOp: "初始化：front=0, middle=1 (dirty=0), back=2"
      };
      draw();
    }

    function publish() {
      const center = +(80 + 24 * Math.sin(state.nextSeq * 0.8)).toFixed(1);
      state.slots[state.back] = { seq: state.nextSeq, center };
      const oldBack = state.back;
      state.back = state.middle;
      state.middle = oldBack;
      state.dirty = true;
      state.lastOp = `Publish(seq=${state.nextSeq}): 写入 slots[${oldBack}] -> atomic exchange(acq_rel) 使 middle=${oldBack}|dirty, 新 back=${state.back}`;
      state.nextSeq++;
      draw();
    }

    function read() {
      if (state.dirty) {
        const oldFront = state.front;
        state.front = state.middle;
        state.middle = oldFront;
        state.dirty = false;
        const v = state.slots[state.front];
        state.lastOp = `Read(): 检测到 dirty=1 -> atomic exchange(acq_rel) 换入 slots[${state.front}] (seq=${v.seq}, center=${v.center}), 释放旧 front=${oldFront} 到 middle`;
      } else {
        const v = state.slots[state.front];
        state.lastOp = `Read(): dirty=0 -> 跳过交换，直接无锁复用 slots[${state.front}] (seq=${v.seq}, center=${v.center})`;
      }
      draw();
    }

    function draw() {
      const W = canvas.width, H = canvas.height;
      ctx.clearRect(0, 0, W, H);
      for (let i = 0; i < 3; i++) {
        const x = 60 + i * 280, y = 36, bw = 220, bh = 128;
        let role = "", bg = "#f8fafc", border = "#94a3b8";
        if (i === state.back) { role = "back_ (写端独占)"; bg = "#eff6ff"; border = "#1d4ed8"; }
        else if (i === state.middle) { role = `middle_ (${state.dirty ? "dirty=1 待读" : "dirty=0"})`; bg = state.dirty ? "#fffbeb" : "#f1f5f9"; border = state.dirty ? "#b45309" : "#64748b"; }
        else if (i === state.front) { role = "front_ (读端独占)"; bg = "#ecfdf5"; border = "#047857"; }

        ctx.fillStyle = bg; ctx.fillRect(x, y, bw, bh);
        ctx.strokeStyle = border; ctx.lineWidth = 2.4; ctx.strokeRect(x, y, bw, bh);
        ctx.fillStyle = "#0f172a"; ctx.font = "bold 14px monospace";
        ctx.fillText(`slots_[${i}]`, x + 14, y + 26);
        ctx.fillStyle = border; ctx.font = "bold 12px sans-serif";
        ctx.fillText(role, x + 14, y + 48);
        ctx.fillStyle = "#334155"; ctx.font = "13px monospace";
        ctx.fillText(`center_seq = ${state.slots[i].seq}`, x + 14, y + 82);
        ctx.fillText(`turning_center = ${state.slots[i].center}`, x + 14, y + 106);
      }
      readout.textContent = state.lastOp;
    }

    container.querySelector("#tb-pub").addEventListener("click", publish);
    container.querySelector("#tb-read").addEventListener("click", read);
    container.querySelector("#tb-reset").addEventListener("click", reset);
    container.querySelector("#tb-auto").addEventListener("click", () => {
      let step = 0;
      const timer = setInterval(() => {
        if (step % 4 === 0) publish(); else read();
        if (++step >= 12) clearInterval(timer);
      }, 260);
    });
    reset();
  }

  function initTimelineDemo(container) {
    container.innerHTML = wrapDemoCard(
      "demo-timeline",
      "演示 5B：视觉 ~52 FPS 与控制 200 Hz 双时间轴及 D 项门控",
      "展示 center_seq 仅在新帧到达时更新微分、断帧 >10 拍（>50 ms）后按 0.75 指数衰减",
      "时间网格为理想 5 ms 节拍与 19.2 ms 视觉帧（支持人工注入丢帧）之简化时序示意，非实车时间戳截图。",
      `
        <div class="demo-controls">
          <label>丢帧模拟:
            <select id="tl-drop">
              <option value="none" selected>正常 ~52 FPS (每19.2ms一帧)</option>
              <option value="drop2">模拟连续丢 3 帧 (>50ms 无新帧)</option>
            </select>
          </label>
          <span style="color:#475569;">图例：蓝柱=重算帧D | 灰柱=复用D | 红柱=超过10拍触发 0.75 衰减</span>
        </div>
        <canvas id="tl-canvas" class="demo-canvas" width="900" height="210"></canvas>
        <div id="tl-readout" class="demo-readout"></div>
      `
    );

    const dropEl = container.querySelector("#tl-drop");
    const canvas = container.querySelector("#tl-canvas");
    const readout = container.querySelector("#tl-readout");
    const ctx = canvas.getContext("2d");

    function draw() {
      const dropMode = dropEl.value === "drop2";
      const maxMs = 120;
      const frames = [];
      for (let t = 5, seq = 1; t <= maxMs; t += 19.2, seq++) {
        if (dropMode && seq >= 2 && seq <= 4) continue; // ~77ms gap
        frames.push({ t, seq, err: 12 * Math.sin(seq * 0.9) });
      }

      const W = canvas.width, H = canvas.height;
      ctx.clearRect(0, 0, W, H);
      const pad = { l: 78, r: 22, t: 22, b: 30 };
      const pw = W - pad.l - pad.r;
      const xToPx = (ms) => pad.l + (ms / maxMs) * pw;

      // Track labels
      ctx.fillStyle = "#0f172a"; ctx.font = "bold 12px sans-serif";
      ctx.fillText("视觉帧", 14, 58);
      ctx.fillText("5ms 控制", 14, 128);
      ctx.strokeStyle = "#cbd5e1";
      ctx.beginPath(); ctx.moveTo(pad.l, 54); ctx.lineTo(pad.l + pw, 54); ctx.stroke();
      ctx.beginPath(); ctx.moveTo(pad.l, 124); ctx.lineTo(pad.l + pw, 124); ctx.stroke();

      // Draw vision arrivals
      frames.forEach((f) => {
        const x = xToPx(f.t);
        ctx.fillStyle = "#1d4ed8";
        ctx.fillRect(x - 4, 34, 8, 36);
        ctx.fillStyle = "#1e3a8a"; ctx.font = "10px monospace";
        ctx.fillText("s" + f.seq, x - 8, 28);
      });

      // Step 5ms ticks
      let appliedSeq = 0, ticksSince = 0, elapsed = 0, lastErr = 0, dFilt = 0;
      let updateCnt = 0, decayCnt = 0;
      for (let t = 5; t <= maxMs; t += 5) {
        if (ticksSince < 11) ticksSince++;
        elapsed += 0.005;
        let latest = null;
        for (const f of frames) { if (f.t <= t) latest = f; }
        const curSeq = latest ? latest.seq : 0;
        const curErr = latest ? latest.err : 0;
        let kind = "reuse";
        if (curSeq !== appliedSeq && curSeq > 0) {
          const dtF = clamp(elapsed, 0.001, 0.050);
          const rawD = clamp((curErr - lastErr) / dtF, -1000, 1000);
          dFilt = 0.75 * dFilt + 0.25 * rawD;
          lastErr = curErr; appliedSeq = curSeq; ticksSince = 0; elapsed = 0;
          kind = "update"; updateCnt++;
        } else if (ticksSince > 10) {
          dFilt *= 0.75;
          kind = "decay"; decayCnt++;
        }

        const x = xToPx(t);
        ctx.fillStyle = kind === "update" ? "#1d4ed8" : (kind === "decay" ? "#be123c" : "#94a3b8");
        ctx.fillRect(x - 3, kind === "update" ? 96 : 106, 6, kind === "update" ? 36 : 26);
        if (t % 20 === 0) {
          ctx.fillStyle = "#64748b"; ctx.font = "10px monospace";
          ctx.fillText(t + "ms", x - 12, 168);
        }
      }
      readout.textContent = `120 ms 内共 24 个控制拍 | 帧门控更新 D 项: ${updateCnt} 次 | 复用旧 D: ${24 - updateCnt - decayCnt} 次 | >10 拍断帧衰减: ${decayCnt} 次`;
    }

    dropEl.addEventListener("change", draw);
    draw();
  }

  function mountForModule(container, demoId) {
    if (!container) return;
    if (demoId === "demo-nl-p") initNonlinearP(container);
    else if (demoId === "demo-lpf") initLpfDemo(container);
    else if (demoId === "demo-ff-pi") initFfPiDemo(container);
    else if (demoId === "demo-block") initBlockDiagram(container);
    else if (demoId === "demo-diff") initDiffDemo(container);
    else if (demoId === "demo-corridor") initCorridorDemo(container);
    else if (demoId === "demo-triple-buf") initTripleBufDemo(container);
    else if (demoId === "demo-timeline") initTimelineDemo(container);
  }

  return { mountForModule };
})();
