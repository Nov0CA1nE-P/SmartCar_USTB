(function () {
  const D = window.SHOWCASE_DATA;
  const Demos = window.SHOWCASE_DEMOS;
  const STORAGE_KEY = "smartcar_ustb_ws_root";

  let state = {
    view: "overview",
    route: null,
    mode: "showcase",
    suppOpen: false,
    wsRoot: loadWsRoot()
  };

  function loadWsRoot() {
    try {
      const saved = localStorage.getItem(STORAGE_KEY);
      if (saved && saved.trim()) return saved.trim().replace(/\/+$/, "");
    } catch (_) {}
    return D.meta.defaultMacRoot;
  }

  function saveWsRoot(val) {
    const cleaned = (val || "").trim().replace(/\\/g, "/").replace(/\/+$/, "");
    state.wsRoot = cleaned || D.meta.defaultMacRoot;
    try { localStorage.setItem(STORAGE_KEY, state.wsRoot); } catch (_) {}
    syncWsUi();
    render();
  }

  function escapeHtml(str) {
    return String(str)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;");
  }

  function showToast(msg) {
    const el = document.getElementById("toast");
    el.textContent = msg;
    el.classList.remove("hidden");
    clearTimeout(showToast._t);
    showToast._t = setTimeout(() => el.classList.add("hidden"), 2200);
  }

  function copyText(text, label) {
    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(text).then(() => showToast(`已复制${label}`)).catch(() => fallbackCopy(text, label));
    } else {
      fallbackCopy(text, label);
    }
  }

  function fallbackCopy(text, label) {
    const ta = document.createElement("textarea");
    ta.value = text;
    ta.style.position = "fixed";
    ta.style.opacity = "0";
    document.body.appendChild(ta);
    ta.select();
    try {
      document.execCommand("copy");
      showToast(`已复制${label}`);
    } catch (_) {
      showToast("复制失败，请手动选中复制");
    }
    document.body.removeChild(ta);
  }

  function buildCodeG(relPath, line) {
    return `code -g "${state.wsRoot}/${relPath}:${line}"`;
  }

  function buildVscodeUri(relPath, line) {
    const abs = `${state.wsRoot}/${relPath}`.replace(/\\/g, "/");
    const prefix = abs.startsWith("/") ? "vscode://file" : "vscode://file/";
    return `${prefix}${encodeURI(abs)}:${line}`;
  }

  function buildGithubUrl(relPath, startLine, endLine) {
    const range = endLine && endLine !== startLine ? `#L${startLine}-L${endLine}` : `#L${startLine}`;
    return `${D.meta.githubRepo}/blob/${D.meta.githubBranch}/${relPath}${range}`;
  }

  function syncWsUi() {
    const input = document.getElementById("ws-root-input");
    const tag = document.getElementById("ws-preset-tag");
    if (input) input.value = state.wsRoot;
    if (tag) {
      if (state.wsRoot === D.meta.defaultMacRoot) tag.textContent = "macOS";
      else if (D.meta.defaultWinRoot && state.wsRoot.toLowerCase() === D.meta.defaultWinRoot.toLowerCase()) tag.textContent = "Windows";
      else tag.textContent = "自定义";
    }
  }

  function renderNav() {
    const primaryEl = document.getElementById("nav-primary");
    const suppEl = document.getElementById("nav-supplemental");

    const mkBtn = (m) => `
      <button class="nav-item ${state.view === m.id ? "active" : ""}" data-view="${m.id}" type="button">
        <span class="nav-code">${m.code}</span>
        <span class="nav-text">${escapeHtml(m.title.replace(/^补充：/, ""))}</span>
      </button>
    `;

    primaryEl.innerHTML = D.modules.filter((m) => m.category === "primary").map(mkBtn).join("");
    suppEl.innerHTML = D.modules.filter((m) => m.category === "supplemental").map(mkBtn).join("");

    const suppActive = D.modules.some((m) => m.category === "supplemental" && m.id === state.view);
    if (suppActive) state.suppOpen = true;
    suppEl.className = state.suppOpen ? "" : "nav-collapsed";
    document.getElementById("supp-arrow").textContent = state.suppOpen ? "▾" : "▸";
    document.getElementById("supp-toggle").setAttribute("aria-expanded", String(state.suppOpen));

    document.querySelectorAll(".nav-item[data-view]").forEach((btn) => {
      btn.classList.toggle("active", btn.getAttribute("data-view") === state.view);
      btn.onclick = () => {
        setView(btn.getAttribute("data-view"));
        document.getElementById("sidebar").classList.remove("open");
      };
    });

    document.querySelectorAll(".pill-btn[data-route]").forEach((btn) => {
      btn.classList.toggle("active", btn.getAttribute("data-route") === state.route);
    });
  }

  function renderRouteBanner() {
    const banner = document.getElementById("route-banner");
    if (!state.route) {
      banner.classList.add("hidden");
      banner.innerHTML = "";
      return;
    }
    const r = D.routes.find((x) => x.id === state.route);
    if (!r) return;
    banner.classList.remove("hidden");
    banner.innerHTML = `
      <div>
        <strong>当前展示路线：${escapeHtml(r.name)}</strong>
        <span style="font-size:12px;color:#1e40af;margin-left:8px;">${escapeHtml(r.goal)}</span>
      </div>
      <div class="route-steps-inline">
        ${r.steps.map((s, idx) => `
          <button type="button" class="route-chip ${s.view === state.view ? "current" : ""}" data-jump="${s.view}" title="${escapeHtml(s.focus)}">
            ${idx + 1}. ${escapeHtml(s.time)}
          </button>
        `).join("")}
        <button type="button" class="btn btn-xs" id="clear-route-btn">退出路线</button>
      </div>
    `;
    banner.querySelectorAll("[data-jump]").forEach((b) => {
      b.addEventListener("click", () => setView(b.getAttribute("data-jump")));
    });
    banner.querySelector("#clear-route-btn").addEventListener("click", () => {
      state.route = null;
      renderNav();
      renderRouteBanner();
    });
  }

  function renderStatusBadges(status) {
    return D.evidenceLegend.map((item) => {
      const ok = Boolean(status[item.key]);
      return `<span class="badge ${ok ? item.cls : "badge-slate"}" style="${ok ? "" : "opacity:0.45;text-decoration:line-through;"}">${ok ? "✓" : "–"} ${item.label}</span>`;
    }).join(" ");
  }

  function renderCodeRef(ref) {
    const ghLink = ref.trackedOnGitHub
      ? `<a class="code-btn" href="${buildGithubUrl(ref.file, ref.startLine, ref.endLine)}" target="_blank" rel="noopener">GitHub 行</a>`
      : `<span class="badge badge-slate">仅本地归档</span>`;
    return `
      <div class="code-card">
        <div class="code-toolbar">
          <div>
            <div class="code-loc">${escapeHtml(ref.file)}:${ref.startLine}–${ref.endLine}</div>
            <div class="code-fn">函数/符号: ${escapeHtml(ref.func)} · 搜索词: <code>${escapeHtml(ref.keyword)}</code></div>
          </div>
          <div class="code-actions">
            <button type="button" class="code-btn" data-copy="${escapeHtml(ref.file + ":" + ref.anchorLine)}" data-label="文件路径">复制路径</button>
            <button type="button" class="code-btn" data-copy-g="${escapeHtml(ref.file)}" data-line="${ref.anchorLine}">复制 code -g</button>
            <a class="code-btn" href="${buildVscodeUri(ref.file, ref.anchorLine)}">VS Code 打开</a>
            ${ghLink}
          </div>
        </div>
        <pre class="code-pre">${escapeHtml(ref.snippet)}</pre>
      </div>
    `;
  }

  function renderOverview() {
    const primaryModules = D.modules.filter((m) => m.category === "primary");
    const pipeNodesSvg = D.pipelineNodes.map((n, idx) => {
      const arrow = idx < D.pipelineNodes.length - 1
        ? `<line x1="${n.x + n.w}" y1="${n.y + n.h / 2}" x2="${D.pipelineNodes[idx + 1].x - 4}" y2="${n.y + n.h / 2}" stroke="#475569" stroke-width="2" marker-end="url(#ov-arr)"/>`
        : "";
      return `
        <g class="pipe-node" data-jump="${n.target}">
          <rect x="${n.x}" y="${n.y}" width="${n.w}" height="${n.h}" rx="7" fill="#ffffff" stroke="#cbd5e1" stroke-width="1.5"/>
          <text x="${n.x + 10}" y="${n.y + 26}" font-size="12.5" font-weight="700" fill="#0f172a">${escapeHtml(n.title)}</text>
          <text x="${n.x + 10}" y="${n.y + 46}" font-size="10.5" fill="#475569">${escapeHtml(n.sub)}</text>
        </g>
        ${arrow}
      `;
    }).join("");

    return `
      <div class="page-header">
        <div class="page-kicker">
          <span class="badge badge-blue">校赛特等奖第一名 · ${escapeHtml(D.meta.championPreset)}</span>
          <span class="badge badge-green">实际比赛固化版本</span>
          <span class="badge badge-slate">${escapeHtml(D.meta.platform)}</span>
        </div>
        <h1 class="page-title">${escapeHtml(D.meta.project)} 作品技术展示台</h1>
        <p class="page-subtitle">30 秒看清成果、平台、工程数据流与核心技术亮点（全部源码片段与行号均核对自 <code>${escapeHtml(D.meta.sourceRoot)}</code>）。</p>
      </div>

      <div class="grid-4">
        ${D.kpis.map((k) => `
          <div class="kpi-card">
            <div class="kpi-label">${escapeHtml(k.label)}</div>
            <div class="kpi-value">${escapeHtml(k.value)}</div>
            <div class="kpi-desc">${escapeHtml(k.desc)}</div>
          </div>
        `).join("")}
      </div>

      <div class="card">
        <h2 class="section-title">
          <span>整车工程数据流与双循环闭环（点击任意节点直达对应模块）</span>
          <span class="badge badge-slate">主循环 ~52 FPS · 控制循环 200 Hz</span>
        </h2>
        <div class="pipeline-wrap">
          <svg class="pipeline-svg" viewBox="0 0 1020 170">
            <defs>
              <marker id="ov-arr" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="6" markerHeight="6" orient="auto-start-reverse">
                <path d="M 0 1 L 10 5 L 0 9 z" fill="#475569"/>
              </marker>
            </defs>
            ${pipeNodesSvg}
            <!-- Feedback loop: Encoder -> Speed control -->
            <path d="M 930 92 L 930 142 L 760 142 L 760 96" fill="none" stroke="#047857" stroke-width="2" marker-end="url(#ov-arr)"/>
            <rect x="780" y="128" width="128" height="26" rx="5" fill="#ecfdf5" stroke="#047857" stroke-width="1.2"/>
            <text x="789" y="145" font-size="11" font-weight="600" fill="#065f46">编码器 200Hz LPF 反馈</text>

            <!-- Side buses -->
            <g class="pipe-node" data-jump="m3">
              <rect x="164" y="118" width="240" height="36" rx="6" fill="#f1f5f9" stroke="#94a3b8"/>
              <text x="176" y="140" font-size="11.5" fill="#334155">旁路观测：200Hz 遥测 + ROI 灰度录像</text>
            </g>
            <g class="pipe-node" data-jump="s2">
              <rect x="424" y="118" width="260" height="36" rx="6" fill="#f1f5f9" stroke="#94a3b8"/>
              <text x="436" y="140" font-size="11.5" fill="#334155">异步任务：NCNN 预推理缓存 + 蜂鸣播报</text>
            </g>
          </svg>
        </div>
      </div>

      <div class="card">
        <h2 class="section-title">核心展示模块（面试优先讲解 1–6）</h2>
        <div class="grid-3" style="margin-bottom:0;">
          ${primaryModules.map((m) => `
            <button type="button" class="module-card-btn" data-jump="${m.id}">
              <div style="display:flex;justify-content:space-between;align-items:center;">
                <span class="badge badge-blue">模块 ${m.code}</span>
                <span style="font-size:11px;color:#047857;">→ 点击展开</span>
              </div>
              <strong>${escapeHtml(m.title)}</strong>
              <span style="font-size:12px;color:#475569;">${escapeHtml(m.tagline)}</span>
            </button>
          `).join("")}
        </div>
      </div>

      <div class="grid-2">
        <div class="card" style="margin-bottom:0;">
          <h2 class="section-title">个人工程贡献与 AI 协作诚实边界</h2>
          <p style="margin:0 0 6px;font-size:12.5px;font-weight:600;color:#047857;">已核实个人贡献：</p>
          <ul style="margin:0 0 10px;padding-left:18px;font-size:12.5px;">
            ${D.contributionBoundary.verifiedPersonal.map((x) => `<li>${escapeHtml(x)}</li>`).join("")}
          </ul>
          <p style="margin:0 0 6px;font-size:12.5px;font-weight:600;color:#1d4ed8;">AI 辅助角色：</p>
          <ul style="margin:0;padding-left:18px;font-size:12.5px;">
            ${D.contributionBoundary.aiRole.map((x) => `<li>${escapeHtml(x)}</li>`).join("")}
          </ul>
        </div>
        <div class="card study-only" style="margin-bottom:0;">
          <h2 class="section-title">版本边界与四态证据图例</h2>
          <div class="callout callout-amber" style="margin-top:0;">
            <strong>版本说明：</strong>本共享仓库的 <code>firmware/</code> 对应归档 P1C；R6/P1D 历史实验源码和其原始日志未纳入当前仓库。
          </div>
          <div style="display:flex;flex-direction:column;gap:6px;font-size:12px;">
            ${D.evidenceLegend.map((e) => `
              <div><span class="badge ${e.cls}">${e.label}</span> <span style="color:#475569;margin-left:6px;">${escapeHtml(e.desc)}</span></div>
            `).join("")}
          </div>
        </div>
      </div>
    `;
  }

  function renderModule(m) {
    const casesHtml = m.realCases ? `
      <div class="card">
        <h2 class="section-title">调试案例 <span class="badge badge-amber">原始记录未随仓库提供</span></h2>
        <p style="margin:0 0 8px;color:#92400e;font-size:12px;">以下数据是历史材料转录，不是本轮独立复算结果；避免把时间相关性说成单一根因。</p>
        <div class="grid-3" style="margin-bottom:0;">
          ${m.realCases.map((c) => `
            <div style="border:1px solid #e2e8f0;border-radius:6px;padding:10px 12px;background:#f8fafc;">
              <strong style="font-size:13px;">${escapeHtml(c.title)}</strong>
              <div style="font-size:11px;color:#64748b;margin:4px 0 6px;">${escapeHtml(c.source)}</div>
              <div style="font-size:12.5px;color:#334155;">${escapeHtml(c.detail)}</div>
            </div>
          `).join("")}
        </div>
      </div>
    ` : "";

    const telTableHtml = m.telemetryTable ? `
      <div class="card">
        <h2 class="section-title">实车 200 Hz 遥测分口径统计 <span class="badge badge-green">实车实测</span></h2>
        <div style="font-size:12px;color:#475569;margin-bottom:6px;">${escapeHtml(m.telemetryTable.caption)}</div>
        <div class="table-wrap">
          <table>
            <thead><tr>${m.telemetryTable.headers.map((h) => `<th>${escapeHtml(h)}</th>`).join("")}</tr></thead>
            <tbody>
              ${m.telemetryTable.rows.map((r) => `<tr>${r.map((c) => `<td>${escapeHtml(c)}</td>`).join("")}</tr>`).join("")}
            </tbody>
          </table>
        </div>
      </div>
    ` : "";

    const demosHtml = (m.demos || []).map((id) => `<div id="slot-${id}"></div>`).join("");

    return `
      <div class="page-header">
        <div class="page-kicker">
          <span class="badge badge-blue">模块 ${m.code}</span>
          <span class="study-only">${renderStatusBadges(m.status)}</span>
        </div>
        <h1 class="page-title">${escapeHtml(m.title)}</h1>
        <p class="page-subtitle">${escapeHtml(m.tagline)}</p>
        <div class="study-only" style="font-size:12px;color:#475569;margin-top:6px;"><strong>证据口径：</strong>${escapeHtml(m.statusNote)}</div>
      </div>

      <div class="grid-2">
        <div class="card" style="margin-bottom:0;">
          <h2 class="section-title">1. 为什么需要这个设计（解决的实际问题）</h2>
          <ul style="margin:0;padding-left:18px;">
            ${m.problem.map((p) => `<li style="margin-bottom:6px;">${escapeHtml(p)}</li>`).join("")}
          </ul>
        </div>
        <div class="card" style="margin-bottom:0;">
          <h2 class="section-title">2. 原理与工程实现边界</h2>
          <ul style="margin:0;padding-left:18px;">
            ${m.principle.map((p) => `<li style="margin-bottom:6px;">${escapeHtml(p)}</li>`).join("")}
          </ul>
        </div>
      </div>

      <div class="card study-only">
        <h2 class="section-title">3. 核心公式与版本启用细节</h2>
        <div class="formula-box">${m.formulas.map((f) => `<div>${escapeHtml(f)}</div>`).join("")}</div>
        <ul style="margin:8px 0 0;padding-left:18px;font-size:13px;">
          ${m.implementationNotes.map((n) => `<li style="margin-bottom:4px;">${escapeHtml(n)}</li>`).join("")}
        </ul>
      </div>

      ${casesHtml}
      ${telTableHtml}
      ${demosHtml}

      <div class="card">
        <h2 class="section-title">4. 精选真实源码（P1C 冠军版）</h2>
        ${m.codeRefs.map(renderCodeRef).join("")}
      </div>

      <div class="card study-only">
        <h2 class="section-title">5. 实测验证证据与局限性</h2>
        <ul style="margin:0;padding-left:18px;">
          ${m.evidence.map((e) => `<li style="margin-bottom:5px;">${escapeHtml(e)}</li>`).join("")}
        </ul>
      </div>

      <div class="card study-only">
        <h2 class="section-title">6. 面试官高频追问（点击展开参考回答）</h2>
        ${m.qas.map((qa, i) => `
          <div class="qa-item">
            <button type="button" class="qa-q" data-qa="${i}">
              <span>Q${i + 1}: ${escapeHtml(qa.q)}</span>
              <span>▾</span>
            </button>
            <div class="qa-a hidden">${escapeHtml(qa.a)}</div>
          </div>
        `).join("")}
      </div>
    `;
  }

  function renderVscodeView() {
    return `
      <div class="page-header">
        <div class="page-kicker">
          <span class="badge badge-blue">交付物 C · 现场源码直达</span>
          <span class="badge badge-slate">当前根目录: ${escapeHtml(state.wsRoot)}</span>
        </div>
        <h1 class="page-title">VS Code 现场源码导航（按展示顺序 11 个核心点）</h1>
        <p class="page-subtitle">点击“复制 code -g”可在 Mac/Windows 终端一键拉起 VS Code 精准定位；若行号偏移可用唯一关键词 Ctrl+F 搜索。</p>
      </div>

      <div class="card">
        <div class="table-wrap">
          <table>
            <thead>
              <tr>
                <th>顺序</th>
                <th>模块与函数</th>
                <th>路径与行号</th>
                <th>打开后第一句话</th>
                <th>快捷操作</th>
              </tr>
            </thead>
            <tbody>
              ${D.vscodeStops.map((s) => `
                <tr>
                  <td><strong>#${s.order}</strong></td>
                  <td>
                    <div><strong>${escapeHtml(s.title)}</strong></div>
                    <div style="font-size:11.5px;color:#475569;"><code>${escapeHtml(s.func)}</code></div>
                    <div style="font-size:11.5px;color:#64748b;margin-top:4px;">关键词: <code>${escapeHtml(s.keyword)}</code></div>
                  </td>
                  <td>
                    <code style="word-break:break-all;">${escapeHtml(s.file)}:${s.line}–${s.endLine}</code>
                    <div style="font-size:11.5px;color:#475569;margin-top:4px;">${escapeHtml(s.showWhat)}</div>
                  </td>
                  <td style="font-size:12px;">${escapeHtml(s.firstSentence)}</td>
                  <td>
                    <div style="display:flex;flex-direction:column;gap:4px;">
                      <button type="button" class="btn btn-xs" data-copy="${escapeHtml(s.file + ":" + s.line)}" data-label="路径">复制路径</button>
                      <button type="button" class="btn btn-xs btn-primary" data-copy-g="${escapeHtml(s.file)}" data-line="${s.line}">复制 code -g</button>
                      <a class="btn btn-xs" href="${buildVscodeUri(s.file, s.line)}">VS Code 打开</a>
                      <a class="btn btn-xs" href="${buildGithubUrl(s.file, s.line, s.endLine)}" target="_blank" rel="noopener">GitHub 行</a>
                    </div>
                  </td>
                </tr>
              `).join("")}
            </tbody>
          </table>
        </div>
      </div>
    `;
  }

  function renderRoutesView() {
    return `
      <div class="page-header study-only">
        <div class="page-kicker">
          <span class="badge badge-blue">面试表达路线</span>
          <span class="badge badge-red">证据缺失与规则诚实边界</span>
        </div>
        <h1 class="page-title">三套现场展示路线、待补证据与核心补习清单</h1>
        <p class="page-subtitle">建议面试先用“3 分钟核心路线”建立全局印象，再视学长学姐追问进入“5–8 分钟技术深入”。</p>
      </div>

      <div class="grid-3 study-only">
        ${D.routes.map((r) => `
          <div class="card" style="margin-bottom:0;">
            <h2 class="section-title">
              <span>${escapeHtml(r.name)}</span>
              <button type="button" class="btn btn-xs btn-primary" data-activate-route="${r.id}">启用路线栏</button>
            </h2>
            <p style="font-size:12.5px;color:#475569;margin-top:0;">${escapeHtml(r.goal)}</p>
            <ol style="padding-left:18px;margin:0;font-size:12.5px;">
              ${r.steps.map((s) => `
                <li style="margin-bottom:6px;">
                  <strong>[${escapeHtml(s.time)}]</strong> ${escapeHtml(s.focus)}
                  <button type="button" class="btn btn-xs" style="margin-left:4px;" data-jump="${s.view}">跳转</button>
                </li>
              `).join("")}
            </ol>
          </div>
        `).join("")}
      </div>

      <div class="grid-2 study-only" style="margin-top:16px;">
        <div class="card" style="margin-bottom:0;">
          <h2 class="section-title">缺失证据与待核对清单 <span class="badge badge-red">严禁虚构</span></h2>
          <ul style="margin:0 0 10px;padding-left:18px;font-size:12.5px;">
            ${D.missingEvidence.map((x) => `<li style="margin-bottom:5px;">${escapeHtml(x)}</li>`).join("")}
          </ul>
          <div class="callout callout-amber" style="margin-bottom:0;">
            <strong>待本人确认规则项：</strong>${escapeHtml(D.contributionBoundary.pendingConfirmation.join(" "))}
          </div>
        </div>

        <div class="card" style="margin-bottom:0;">
          <h2 class="section-title">面试前最值得补习的 10 个知识点</h2>
          <ul style="margin:0;padding-left:18px;font-size:12.5px;">
            ${D.top10StudyTopics.map((x) => `<li style="margin-bottom:5px;">${escapeHtml(x)}</li>`).join("")}
          </ul>
        </div>
      </div>
    `;
  }

  function setView(viewId) {
    if (viewId === "routes" && state.mode !== "study") state.mode = "study";
    state.view = viewId;
    render();
    document.getElementById("main-content").scrollTop = 0;
  }

  function bindDynamicActions(container) {
    container.querySelectorAll("[data-jump]").forEach((el) => {
      el.addEventListener("click", () => setView(el.getAttribute("data-jump")));
    });
    container.querySelectorAll("[data-copy]").forEach((btn) => {
      btn.addEventListener("click", () => copyText(btn.getAttribute("data-copy"), btn.getAttribute("data-label") || ""));
    });
    container.querySelectorAll("[data-copy-g]").forEach((btn) => {
      btn.addEventListener("click", () => copyText(buildCodeG(btn.getAttribute("data-copy-g"), btn.getAttribute("data-line")), " code -g 命令"));
    });
    container.querySelectorAll("[data-qa]").forEach((btn) => {
      btn.addEventListener("click", () => {
        btn.nextElementSibling.classList.toggle("hidden");
      });
    });
    container.querySelectorAll("[data-activate-route]").forEach((btn) => {
      btn.addEventListener("click", () => {
        state.route = btn.getAttribute("data-activate-route");
        const r = D.routes.find((x) => x.id === state.route);
        if (r && r.steps[0]) state.view = r.steps[0].view;
        render();
      });
    });
  }

  function render() {
    document.body.dataset.mode = state.mode;
    document.querySelectorAll("[data-mode]").forEach((btn) => {
      const active = btn.getAttribute("data-mode") === state.mode;
      btn.classList.toggle("active", active);
      btn.setAttribute("aria-pressed", String(active));
    });
    renderNav();
    renderRouteBanner();
    const container = document.getElementById("view-container");
    if (state.view === "overview") {
      container.innerHTML = renderOverview();
    } else if (state.view === "vscode") {
      container.innerHTML = renderVscodeView();
    } else if (state.view === "routes") {
      container.innerHTML = renderRoutesView();
    } else {
      const m = D.modules.find((x) => x.id === state.view) || D.modules[0];
      container.innerHTML = renderModule(m);
      (m.demos || []).forEach((demoId) => {
        Demos.mountForModule(document.getElementById("slot-" + demoId), demoId);
      });
    }
    bindDynamicActions(container);
  }

  function initGlobalEvents() {
    document.querySelectorAll("[data-mode]").forEach((btn) => {
      btn.addEventListener("click", () => {
        state.mode = btn.getAttribute("data-mode");
        render();
      });
    });

    document.getElementById("supp-toggle").addEventListener("click", () => {
      state.suppOpen = !state.suppOpen;
      renderNav();
    });

    document.querySelectorAll(".pill-btn[data-route]").forEach((btn) => {
      btn.addEventListener("click", () => {
        const rid = btn.getAttribute("data-route");
        if (state.route === rid) {
          state.route = null;
        } else {
          state.route = rid;
          const r = D.routes.find((x) => x.id === rid);
          if (r && r.steps[0]) state.view = r.steps[0].view;
        }
        render();
      });
    });

    const pop = document.getElementById("ws-popover");
    document.getElementById("ws-toggle-btn").addEventListener("click", (e) => {
      e.stopPropagation();
      pop.classList.toggle("hidden");
    });
    pop.addEventListener("click", (e) => e.stopPropagation());
    document.addEventListener("click", () => pop.classList.add("hidden"));

    pop.querySelectorAll("[data-ws]").forEach((btn) => {
      btn.addEventListener("click", () => {
        saveWsRoot(btn.getAttribute("data-ws"));
        showToast("已切换根目录：" + btn.getAttribute("data-tag"));
        pop.classList.add("hidden");
      });
    });
    document.getElementById("ws-save-btn").addEventListener("click", () => {
      saveWsRoot(document.getElementById("ws-root-input").value);
      showToast("已更新自定义根目录");
      pop.classList.add("hidden");
    });

    document.getElementById("sidebar-toggle").addEventListener("click", () => {
      document.getElementById("sidebar").classList.toggle("open");
    });
  }

  syncWsUi();
  initGlobalEvents();
  render();
})();
