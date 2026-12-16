(() => {
  const $ = (id) => document.getElementById(id);
  let state = {
    theme: "light",
    providers: [],
    settings: { autoCc: true, ccApp: "claude", streamWrite: true, filePath: "" },
    status: { text: "", error: false }
  };
  let selectedName = "";
  let creating = false;
  let workModels = [];
  let workCurrentModel = "";
  let keyVisible = false;
  let dragRow = null;
  let modelCatalog = null;
  function applyCatalog(raw) {
    if (!raw || !raw.models) return;
    const map = {};
    for (const k of Object.keys(raw.models)) map[k.toLowerCase()] = raw.models[k];
    modelCatalog = map;
    const mask = $("modalMask");
    if (!mask.hidden && editingDraft && $("mSmart").checked)
      applySmartToDraft();
  }
  function applySmartToDraft() {
    const d = editingDraft;
    const key = stripCtx(d.id).trim().toLowerCase();
    const entry = modelCatalog && key ? modelCatalog[key] : void 0;
    if (entry) {
      d.contextWindow = entry.contextWindow || 0;
      d.maxOutput = entry.maxOutput || 0;
      d.inImage = !!entry.inImage;
      d.inVideo = !!entry.inVideo;
      d.inPdf = !!entry.inPdf;
      d.capStructured = !!entry.capStructured;
      d.capSearch = !!entry.capSearch;
      d.capSystem = !!entry.capSystem;
      if (Array.isArray(entry.thinkLevels) && entry.thinkLevels.length)
        d.thinkLevels = entry.thinkLevels.slice();
    } else {
      d.contextWindow = smartCtx(d.id);
      d.maxOutput = 0;
    }
    syncModal();
  }
  let editingIndex = -1;
  let editingDraft = null;
  let editingOpen = null;
  let confirmCb = null;
  let dragChip = null;
  let dragMoved = false;
  const CXX = window.chrome && window.chrome.webview ? window.chrome.webview : null;
  function post(msg) {
    if (CXX) CXX.postMessage(msg);
    else console.log("[cfg-post]", msg);
  }
  function stripCtx(id) {
    return String(id).replace(/\s*\[(\d+(?:\.\d+)?[kKmM])\]\s*$/, "");
  }
  function ctxBadge(tokens) {
    if (!tokens || tokens < 1e3) return "";
    if (tokens >= 1e6) {
      const quarter = Math.floor(tokens / 25e4);
      const m = quarter / 4;
      const text = quarter % 4 === 0 ? String(m) : quarter % 2 === 0 ? m.toFixed(1) : m.toFixed(2);
      return text + "M";
    }
    if (tokens >= 999500) return "1M";
    if (tokens % 1024 === 0) return `${tokens / 1024}k`;
    if (tokens >= 1e5) return `${Math.round(tokens / 1e3)}k`;
    return String(tokens);
  }
  function smartCtx(id) {
    const m = /\[([0-9]+(?:\.[0-9]+)?)([kKmM])\]/.exec(id);
    if (!m) return 0;
    const amount = Number(m[1]);
    if (!isFinite(amount) || amount <= 0) return 0;
    const unit = m[2].toLowerCase() === "m" ? 1048576 : 1024;
    return Math.round(amount * unit);
  }
  function renderProviders() {
    const box = $("provList");
    box.replaceChildren();
    const provs = state.providers;
    if (!provs.length) {
      const empty = document.createElement("p");
      empty.className = "hint";
      empty.textContent = "\u8FD8\u6CA1\u6709\u6A21\u578B\u914D\u7F6E,\u70B9\u4E0B\u65B9\u300C\u6DFB\u52A0\u300D\u65B0\u5EFA,\u6216\u5BFC\u5165\u73B0\u6709\u914D\u7F6E\u3002";
      box.append(empty);
    }
    for (const p of provs) {
      const row = document.createElement("div");
      row.className = "prov" + (p.name === selectedName && !creating ? " sel" : "");
      row.setAttribute("role", "option");
      row.setAttribute("aria-selected", String(p.name === selectedName && !creating));
      const tile = document.createElement("div");
      tile.className = "tile" + (p.logo.blackPad ? " pad" : "");
      if (p.logo.img) {
        const img = document.createElement("img");
        img.src = "logos/" + p.logo.img;
        img.alt = "";
        tile.append(img);
      } else {
        tile.classList.add("noimg");
        tile.textContent = (p.name.trim().charAt(0) || "?").toUpperCase();
      }
      row.append(tile);
      const mid = document.createElement("div");
      mid.className = "mid";
      const name = document.createElement("div");
      name.className = "pname";
      name.textContent = p.name;
      name.title = p.name;
      mid.append(name);
      const line = document.createElement("div");
      line.className = "pline";
      const model = document.createElement("span");
      model.className = "pmodel";
      const eff = p.models.find((m) => m.id === p.currentModel) || p.models.find((m) => m.enabled) || p.models[0];
      model.textContent = eff ? eff.display : "";
      model.title = eff ? eff.id : "";
      line.append(model);
      if (eff) {
        const ctx = ctxBadge(eff.contextWindow);
        if (ctx) line.append(badge(ctx));
        if (eff.inImage) line.append(badge("\u89C6\u89C9"));
      }
      mid.append(line);
      const st = document.createElement("div");
      st.className = "pstate";
      st.textContent = p.stateLine;
      mid.append(st);
      row.append(mid);
      row.addEventListener("click", () => selectProvider(p.name));
      box.append(row);
    }
    const sel = box.querySelector(".prov.sel");
    if (sel) sel.scrollIntoView({ block: "nearest" });
  }
  const ICONS = {
    // 测连接:插头闪电
    test: '<svg viewBox="0 0 16 16"><path d="M9.5 1.5L4 9h3l-1 5.5L12 7H9l.5-5.5z" fill="none" stroke="currentColor" stroke-width="1.3" stroke-linejoin="round"/></svg>',
    // 编辑:铅笔
    edit: '<svg viewBox="0 0 16 16"><path d="M10.5 2.5l3 3L5 14H2v-3l8.5-8.5z" fill="none" stroke="currentColor" stroke-width="1.3" stroke-linejoin="round"/><path d="M9 4l3 3" fill="none" stroke="currentColor" stroke-width="1.3"/></svg>',
    // 删除:垃圾桶
    del: '<svg viewBox="0 0 16 16"><path d="M2.5 4h11M6 4V2.5h4V4M4 4l.7 9.5h6.6L12 4" fill="none" stroke="currentColor" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"/></svg>'
  };
  function iconBtn(kind, title, cls = "") {
    const b = document.createElement("button");
    b.className = "iconbtn" + (cls ? " " + cls : "");
    b.title = title;
    b.innerHTML = ICONS[kind] || "";
    return b;
  }
  function badge(text, extra) {
    const b = document.createElement("span");
    b.className = "badge" + (extra ? " " + extra : "");
    b.textContent = text;
    return b;
  }
  function fillEditor(p) {
    creating = !p;
    selectedName = p ? p.name : "";
    $("fName").value = p ? p.name : "";
    $("fUrl").value = p ? p.baseUrl : "";
    $("fProto").value = p ? p.protocol : "anthropic";
    $("fKey").value = p ? p.apiKey : "";
    keyVisible = false;
    $("fKey").type = "password";
    $("btnEye").textContent = "\u663E\u793A";
    workModels = (p ? p.models : []).map((m) => ({
      id: m.id,
      enabled: m.enabled,
      contextWindow: m.contextWindow,
      maxOutput: m.maxOutput,
      smartConfig: m.smartConfig,
      thinkLevels: m.thinkLevels.slice(),
      inImage: m.inImage,
      inVideo: m.inVideo,
      inPdf: m.inPdf,
      capStructured: m.capStructured,
      capSearch: m.capSearch,
      capSystem: m.capSystem
    }));
    workCurrentModel = p ? p.currentModel : "";
    $("fromLabel").textContent = p ? p.from ? `\u6765\u6E90:${p.from}(\u526F\u672C,\u4E0D\u5F71\u54CD\u539F\u914D\u7F6E)` : "\u6765\u6E90:\u624B\u52A8\u6DFB\u52A0" : "\u65B0\u5EFA\u6A21\u578B\u914D\u7F6E";
    renderModelRows();
    renderProviders();
  }
  function selectProvider(name) {
    const p = state.providers.find((x) => x.name === name);
    if (!p) return;
    fillEditor(p);
  }
  function renderModelRows() {
    const box = $("modelRows");
    box.replaceChildren();
    if (!workModels.length) {
      const hint = document.createElement("p");
      hint.className = "hint";
      hint.textContent = "\u8FD8\u6CA1\u6709\u6A21\u578B,\u70B9\u53F3\u4E0A\u300C+ \u6DFB\u52A0\u6A21\u578B\u300D\u3002";
      box.append(hint);
      return;
    }
    workModels.forEach((m, i) => {
      const row = document.createElement("div");
      row.className = "mrow-item";
      row.draggable = true;
      row.dataset.idx = String(i);
      row.title = "";
      row.addEventListener("dragstart", (e) => {
        dragRow = row;
        row.classList.add("dragging");
        if (e.dataTransfer) {
          e.dataTransfer.effectAllowed = "move";
          e.dataTransfer.setData("text/plain", m.id);
        }
      });
      row.addEventListener("dragover", (e) => {
        if (!dragRow || dragRow === row) return;
        e.preventDefault();
        const r = row.getBoundingClientRect();
        const after = e.clientY > r.top + r.height / 2;
        box.insertBefore(dragRow, after ? row.nextSibling : row);
      });
      row.addEventListener("dragend", () => {
        row.classList.remove("dragging");
        dragRow = null;
        const order = [];
        box.querySelectorAll(".mrow-item").forEach((el) => {
          const k = Number(el.dataset.idx);
          if (!isNaN(k) && k < workModels.length) order.push(k);
        });
        if (order.length === workModels.length) {
          workModels = order.map((k) => workModels[k]);
          renderModelRows();
        }
      });
      const name = document.createElement("span");
      name.className = "mname";
      name.textContent = stripCtx(m.id) || "(\u672A\u547D\u540D)";
      name.title = m.id;
      row.append(name);
      const ctx = ctxBadge(m.contextWindow);
      if (ctx) row.append(badge(ctx, "outline"));
      if (m.inImage) row.append(badge("\u89C6\u89C9", "outline"));
      const providerActive = !!state.providers.find((x) => x.name === selectedName && x.current);
      if (providerActive && m.id === workCurrentModel) row.append(badge("\u5F53\u524D", "outline cur"));
      const grow = document.createElement("span");
      grow.className = "grow";
      row.append(grow);
      const test = iconBtn("test", "\u6D4B\u8BD5\u8FDE\u63A5(\u7528\u5F53\u524D\u8868\u5355\u53C2\u6570)");
      test.addEventListener("click", (e) => {
        e.stopPropagation();
        setStatus(`\u6B63\u5728\u6D4B\u8BD5 ${stripCtx(m.id)} \u2026`);
        post({ t: "cfg", op: "test", provider: editorPayload(), model: m.id });
      });
      row.append(test);
      const edit = iconBtn("edit", "\u7F16\u8F91\u8BE5\u6A21\u578B(\u4E0A\u4E0B\u6587/\u56DE\u590D\u4E0A\u9650/\u601D\u8003\u6863\u4F4D\u7B49)");
      edit.addEventListener("click", (e) => {
        e.stopPropagation();
        openModelModal(i);
      });
      row.append(edit);
      const del = iconBtn("del", "\u5220\u9664\u8BE5\u6A21\u578B", "danger");
      del.addEventListener("click", (e) => {
        e.stopPropagation();
        const mid = m.id;
        askConfirm(`\u5220\u9664\u6A21\u578B\u300C${stripCtx(mid)}\u300D?`, "\u5220\u9664", true, () => {
          workModels.splice(i, 1);
          if (workCurrentModel === mid)
            workCurrentModel = workModels.length ? workModels[0].id : "";
          renderModelRows();
        });
      });
      row.append(del);
      const tgl = document.createElement("label");
      tgl.className = "toggle";
      tgl.title = "\u542F\u7528/\u505C\u7528\u8BE5\u6A21\u578B(\u505C\u7528\u540E\u4E0D\u51FA\u73B0\u5728\u5207\u6362\u5217\u8868)";
      const cb = document.createElement("input");
      cb.type = "checkbox";
      cb.checked = m.enabled;
      cb.addEventListener("change", () => {
        workModels[i].enabled = cb.checked;
      });
      const track = document.createElement("span");
      tgl.append(cb, track);
      row.append(tgl);
      box.append(row);
    });
  }
  function openModelModal(index) {
    $("noticeMask").hidden = true;
    $("confirmMask").hidden = true;
    editingIndex = index;
    const src = index >= 0 ? workModels[index] : {
      id: "",
      enabled: true,
      contextWindow: 0,
      maxOutput: 0,
      smartConfig: true,
      thinkLevels: ["low", "high"],
      inImage: false,
      inVideo: false,
      inPdf: false,
      capStructured: false,
      capSearch: false,
      capSystem: false
    };
    editingDraft = JSON.parse(JSON.stringify(src));
    editingOpen = JSON.parse(JSON.stringify(src));
    $("mTitle").textContent = index >= 0 ? "\u7F16\u8F91\u6A21\u578B\u914D\u7F6E" : "\u6DFB\u52A0\u6A21\u578B";
    syncModal();
    if (editingDraft.smartConfig && editingDraft.id) applySmartToDraft();
    $("modalMask").hidden = false;
  }
  function closeModelModal() {
    $("modalMask").hidden = true;
    editingDraft = null;
    editingOpen = null;
  }
  function syncModal() {
    const d = editingDraft;
    $("mId").value = d.id;
    $("mSmart").checked = d.smartConfig;
    $("mCtx").value = d.contextWindow ? String(d.contextWindow) : "";
    $("mOut").value = d.smartConfig ? "" : d.maxOutput ? String(d.maxOutput) : "";
    $("mCtx").disabled = d.smartConfig;
    $("mOut").disabled = d.smartConfig;
    $("mInImage").checked = d.inImage;
    $("mInVideo").checked = d.inVideo;
    $("mInPdf").checked = d.inPdf;
    $("mCapStructured").checked = d.capStructured;
    $("mCapSearch").checked = d.capSearch;
    $("mCapSystem").checked = d.capSystem;
    renderChips();
  }
  function renderChips() {
    const box = $("mChips");
    box.replaceChildren();
    for (const lv of editingDraft.thinkLevels) {
      const chip = document.createElement("span");
      chip.className = "chip";
      chip.draggable = true;
      chip.title = "\u62D6\u52A8\u53EF\u8C03\u6574\u987A\u5E8F \xB7 \u70B9\u51FB\u79FB\u9664\u8BE5\u6863\u4F4D";
      chip.dataset.lv = lv;
      chip.textContent = lv;
      const rm = document.createElement("span");
      rm.className = "rm";
      rm.textContent = "\xD7";
      chip.append(rm);
      chip.addEventListener("dragstart", (e) => {
        dragChip = chip;
        dragMoved = false;
        chip.classList.add("dragging");
        if (e.dataTransfer) {
          e.dataTransfer.effectAllowed = "move";
          e.dataTransfer.setData("text/plain", lv);
        }
      });
      chip.addEventListener("dragover", (e) => {
        if (!dragChip || dragChip === chip) return;
        e.preventDefault();
        const r = chip.getBoundingClientRect();
        const after = e.clientX > r.left + r.width / 2;
        box.insertBefore(dragChip, after ? chip.nextSibling : chip);
        dragMoved = true;
      });
      chip.addEventListener("dragend", () => {
        chip.classList.remove("dragging");
        dragChip = null;
        const order = [];
        box.querySelectorAll(".chip").forEach((el) => {
          const v = el.dataset.lv;
          if (v) order.push(v);
        });
        if (order.length === editingDraft.thinkLevels.length)
          editingDraft.thinkLevels = order;
      });
      chip.addEventListener("click", () => {
        if (dragMoved) {
          dragMoved = false;
          return;
        }
        editingDraft.thinkLevels = editingDraft.thinkLevels.filter((x) => x !== lv);
        renderChips();
      });
      box.append(chip);
    }
  }
  function saveModelModal() {
    const d = editingDraft;
    const id = $("mId").value.trim();
    if (!id) {
      notice("\u6A21\u578B ID \u4E0D\u80FD\u4E3A\u7A7A");
      return;
    }
    for (let j = 0; j < workModels.length; ++j) {
      if (j !== editingIndex && workModels[j].id === id) {
        notice(`\u6A21\u578B\u5DF2\u5B58\u5728:${id}`);
        return;
      }
    }
    d.id = id;
    d.smartConfig = $("mSmart").checked;
    d.contextWindow = d.smartConfig ? smartCtx(id) : Math.max(0, Number($("mCtx").value) || 0);
    d.maxOutput = d.smartConfig ? 0 : Math.max(0, Number($("mOut").value) || 0);
    d.inImage = $("mInImage").checked;
    d.inVideo = $("mInVideo").checked;
    d.inPdf = $("mInPdf").checked;
    d.capStructured = $("mCapStructured").checked;
    d.capSearch = $("mCapSearch").checked;
    d.capSystem = $("mCapSystem").checked;
    if (!d.thinkLevels.length) d.thinkLevels = ["low", "high"];
    const oldId = editingIndex >= 0 ? workModels[editingIndex].id : "";
    if (editingIndex >= 0) workModels[editingIndex] = d;
    else {
      workModels.push(d);
      if (!workCurrentModel) workCurrentModel = d.id;
    }
    if (oldId && workCurrentModel === oldId) workCurrentModel = d.id;
    closeModelModal();
    renderModelRows();
    if (!creating && selectedName) post({
      t: "cfg",
      op: "save",
      creating: false,
      originalName: selectedName,
      provider: editorPayload()
    });
  }
  function editorPayload() {
    return {
      name: $("fName").value.trim(),
      baseUrl: $("fUrl").value.trim(),
      protocol: $("fProto").value,
      apiKey: $("fKey").value.trim(),
      models: workModels,
      currentModel: workCurrentModel
    };
  }
  function cmdSave(setCurrent) {
    post({
      t: "cfg",
      op: setCurrent ? "setCurrent" : "save",
      creating,
      originalName: creating ? "" : selectedName,
      provider: editorPayload()
    });
  }
  function notice(text) {
    $("noticeText").textContent = text;
    $("noticeMask").hidden = false;
  }
  function askConfirm(text, okLabel, danger, cb) {
    $("noticeMask").hidden = true;
    $("confirmText").textContent = text;
    const ok = $("confirmOk");
    ok.textContent = okLabel;
    ok.className = danger ? "danger" : "primary";
    confirmCb = cb;
    $("modalMask").hidden = true;
    $("confirmMask").hidden = false;
  }
  function askDelete() {
    if (creating || !selectedName) {
      setStatus("\u6CA1\u6709\u53EF\u5220\u9664\u7684\u6761\u76EE", true);
      return;
    }
    const name = selectedName;
    askConfirm(
      `\u5220\u9664\u300C${name}\u300D?\u53EA\u5F71\u54CD Mswrite \u7684 AI \u52A9\u624B\u3002`,
      "\u5220\u9664",
      true,
      () => post({ t: "cfg", op: "delete", name })
    );
  }
  function setStatus(text, error = false) {
    const el = $("status");
    el.textContent = text;
    el.className = "hint status " + (error ? "err" : "ok");
  }
  function bind() {
    $("btnAdd").addEventListener("click", () => {
      fillEditor(null);
      $("fName").focus();
    });
    $("btnImportMs").addEventListener("click", () => post({ t: "cfg", op: "importMs" }));
    $("btnImportCc").addEventListener("click", () => post({ t: "cfg", op: "importCc" }));
    $("btnEye").addEventListener("click", () => {
      keyVisible = !keyVisible;
      $("fKey").type = keyVisible ? "text" : "password";
      $("btnEye").textContent = keyVisible ? "\u9690\u85CF" : "\u663E\u793A";
    });
    $("btnAddModel").addEventListener("click", () => openModelModal(-1));
    $("btnSave").addEventListener("click", () => cmdSave(false));
    $("btnCurrent").addEventListener("click", () => cmdSave(true));
    $("btnDel").addEventListener("click", askDelete);
    $("btnDone").addEventListener("click", () => post({ t: "cfg", op: "close" }));
    $("autoCc").addEventListener("change", (e) => {
      const on = e.target.checked;
      post({ t: "cfg", op: "autoCc", on });
    });
    $("ccApp").addEventListener("change", (e) => {
      post({ t: "cfg", op: "ccApp", app: e.target.value });
    });
    $("streamWrite").addEventListener("change", (e) => {
      post({ t: "cfg", op: "streamWrite", on: e.target.checked });
    });
    $("mClose").addEventListener("click", closeModelModal);
    $("mCancel").addEventListener("click", closeModelModal);
    $("mSave").addEventListener("click", saveModelModal);
    $("mReset").addEventListener("click", () => {
      editingDraft = JSON.parse(JSON.stringify(editingOpen));
      syncModal();
    });
    $("mSmart").addEventListener("change", (e) => {
      editingDraft.smartConfig = e.target.checked;
      if (editingDraft.smartConfig) applySmartToDraft();
      else syncModal();
    });
    $("mId").addEventListener("input", () => {
      editingDraft.id = $("mId").value.trim();
      if (editingDraft.smartConfig) applySmartToDraft();
    });
    $("mChipAdd").addEventListener("click", () => {
      const inp = $("mChipInput");
      const v = inp.value.trim();
      if (v && !editingDraft.thinkLevels.includes(v)) {
        editingDraft.thinkLevels = editingDraft.thinkLevels.concat(v);
        renderChips();
      }
      inp.value = "";
    });
    $("mChipInput").addEventListener("keydown", (e) => {
      if (e.key === "Enter") $("mChipAdd").click();
    });
    $("modalMask").addEventListener("mousedown", (e) => {
      if (e.target === $("modalMask")) closeModelModal();
    });
    $("confirmCancel").addEventListener("click", () => {
      $("confirmMask").hidden = true;
    });
    $("confirmOk").addEventListener("click", () => {
      $("confirmMask").hidden = true;
      const cb = confirmCb;
      confirmCb = null;
      if (cb) cb();
    });
    document.addEventListener("keydown", (e) => {
      if (e.key === "Escape") {
        if (!$("modalMask").hidden) closeModelModal();
        else if (!$("confirmMask").hidden) $("confirmMask").hidden = true;
        // notice 弹窗没有确定键绑定曾是死锁:Esc 与遮罩点击都能关掉
        else if (!$("noticeMask").hidden) $("noticeMask").hidden = true;
      }
    });
    // notice「确定」按钮的关闭绑定:缺了它,校验提示一弹就再也关不掉,
    // 只能强关对话框丢掉全部未保存配置
    const noticeOkBtn = $("noticeOk");
    if (noticeOkBtn)
      noticeOkBtn.addEventListener("click", () => { $("noticeMask").hidden = true; });
    const noticeMaskEl = $("noticeMask");
    if (noticeMaskEl)
      noticeMaskEl.addEventListener("mousedown", (e) => {
        if (e.target === noticeMaskEl) noticeMaskEl.hidden = true;
      });
  }
  window.mscfg = {
    apply(next) {
      const prevSel = selectedName;
      const prevCreating = creating;
      // 表单是否有未保存的编辑:有就只更新数据/状态,不回填编辑器 ——
      // 老实现每次 C++ 推送(测试连接结果、切开关)都无条件 fillEditor,
      // 用户刚输入未保存的 Key 一测就被回滚成旧值,再点保存存进旧 Key
      const dirtyForm =
        prevCreating ||
        (typeof editorPayload === "function" && (() => {
          try {
            const cur = editorPayload();
            const saved = state.providers.find((x) => x.name === prevSel);
            if (!saved) return true;   // 新建或已被外部删除:一律视为有编辑
            return JSON.stringify(cur) !== JSON.stringify({
              name: saved.name, baseUrl: saved.baseUrl, protocol: saved.protocol,
              apiKey: saved.apiKey, models: saved.models, currentModel: saved.currentModel
            });
          } catch (e) { return true; }
        })());
      state = next;
      if (next.catalog) applyCatalog(next.catalog);
      document.documentElement.setAttribute("data-theme", next.theme || "light");
      if (!dirtyForm) {
        const keepName = prevCreating ? "" : prevSel;
        const target = next.providers.find((p) => p.name === keepName) || next.providers[0] || null;
        fillEditor(target);
      } else if (!creating) {
        // 有未保存编辑:保持当前表单,但若当前供应商已被外部删掉,
        // 留着会指向不存在的条目 —— 回退到第一条并把状态说明清楚
        const stillThere = next.providers.some((p) => p.name === prevSel);
        if (!stillThere) {
          setStatus("\u5F53\u524D\u914D\u7F6E\u5DF2\u88AB\u5220\u9664,\u8868\u5355\u5DF2\u91CD\u7F6E", true);
          fillEditor(next.providers[0] || null);
        }
      }
      $("autoCc").checked = next.settings.autoCc;
      $("ccApp").value = next.settings.ccApp;
      $("streamWrite").checked = next.settings.streamWrite;
      $("pathHint").textContent = "\u4FDD\u5B58\u5230 " + next.settings.filePath;
      if (next.status.text) setStatus(next.status.text, next.status.error);
      else if (!dirtyForm) setStatus("");
    }
  };
  bind();
})();
