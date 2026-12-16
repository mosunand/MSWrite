// aiconfig-src.ts — AI 供应商设置(网页版):纯 UI,业务校验/落盘在 C++。
// 构建:npx esbuild resources/web/aiconfig-src.ts --outfile=resources/web/aiconfig.js --format=iife

interface CfgModelCaps {
  contextWindow: number;
  maxOutput: number;
  smartConfig: boolean;
  thinkLevels: string[];
  inImage: boolean;
  inVideo: boolean;
  inPdf: boolean;
  capStructured: boolean;
  capSearch: boolean;
  capSystem: boolean;
}

interface CfgModel extends CfgModelCaps {
  id: string;
  display: string;
  badges: string[];
  enabled: boolean;
  isCurrent: boolean;
}

interface CfgProvider {
  name: string;
  current: boolean;
  protocol: string;
  baseUrl: string;
  apiKey: string;
  from: string;
  models: CfgModel[];
  currentModel: string;
  logo: { img: string; blackPad: boolean };
  stateLine: string;
}

interface CfgSettings {
  autoCc: boolean;
  ccApp: string;
  streamWrite: boolean;
  filePath: string;
}

interface CfgState {
  theme: string;
  providers: CfgProvider[];
  settings: CfgSettings;
  status: { text: string; error: boolean };
  catalog?: any;   // 模型能力目录(C++ 读取项目根 modelsetting.json 后下发)
}

interface WorkModel extends CfgModelCaps {
  id: string;
  enabled: boolean;
}

const $ = <T extends HTMLElement = HTMLElement>(id: string): T =>
  document.getElementById(id) as T;

let state: CfgState = {
  theme: 'light',
  providers: [],
  settings: { autoCc: true, ccApp: 'claude', streamWrite: true, filePath: '' },
  status: { text: '', error: false },
};
let selectedName = '';       // 已保存供应商的选中项
let creating = false;        // 新建态
let workModels: WorkModel[] = [];
let workCurrentModel = '';
let keyVisible = false;
let dragRow: HTMLElement | null = null;   // 模型行拖动排序:源行
// 模型能力目录(modelsetting.json):智能配置按模型名自动映射能力
interface ModelCapEntry {
  contextWindow?: number; maxOutput?: number;
  inImage?: boolean; inVideo?: boolean; inPdf?: boolean;
  capStructured?: boolean; capSearch?: boolean; capSystem?: boolean;
  thinkLevels?: string[];
}
let modelCatalog: Record<string, ModelCapEntry> | null = null;
// 目录内容由 C++ 读取项目根目录 modelsetting.json 后随 state 下发,
// 前端不再 fetch 文件(原先只能放在 resources/web 深处)
function applyCatalog(raw: any): void {
  if (!raw || !raw.models) return;
  const map: Record<string, ModelCapEntry> = {};
  for (const k of Object.keys(raw.models)) map[k.toLowerCase()] = raw.models[k];
  modelCatalog = map;
  const mask = $('modalMask') as HTMLElement;
  if (!mask.hidden && editingDraft && ($('mSmart') as HTMLInputElement).checked)
    applySmartToDraft();
}
// 智能配置:目录优先(模型名不区分大小写、忽略 [1M]/[128k] 后缀),
// 未收录时按后缀推断上下文、其余保持默认
function applySmartToDraft(): void {
  const d = editingDraft!;
  const key = stripCtx(d.id).trim().toLowerCase();
  const entry = (modelCatalog && key) ? modelCatalog[key] : undefined;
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
let editingIndex = -1;       // 模型弹窗:编辑的下标(-1 = 新增)
let editingDraft: WorkModel | null = null;
let editingOpen: WorkModel | null = null;
let confirmCb: (() => void) | null = null;
let dragChip: HTMLElement | null = null;   // 推理等级拖动排序:源 chip
let dragMoved = false;                      // 本次是否为拖动(抑制误触移除)

const CXX = (window as any).chrome && (window as any).chrome.webview
  ? (window as any).chrome.webview
  : null;

function post(msg: Record<string, unknown>): void {
  if (CXX) CXX.postMessage(msg);
  else console.log('[cfg-post]', msg);
}

// ── 纯函数(与 C++ 对应实现保持同一语义)──────────────────────────
function stripCtx(id: string): string {
  return String(id).replace(/\s*\[(\d+(?:\.\d+)?[kKmM])\]\s*$/, '');
}
function ctxBadge(tokens: number): string {
  if (!tokens || tokens < 1000) return '';   // 无意义的零头数值不画徽章
  // M 档:100 万 = 1M;刚超过 100 万仍算 1M;每超 25%(25 万)进一档:
  // 1.25M / 1.5M / 1.75M / 2M …(1000000 与 1048576 都显示 1M)
  if (tokens >= 1000000) {
    const quarter = Math.floor(tokens / 250000);      // 以 25 万为一档
    const m = quarter / 4;
    const text = quarter % 4 === 0 ? String(m)
               : quarter % 2 === 0 ? m.toFixed(1)
               : m.toFixed(2);
    return text + 'M';
  }
  if (tokens >= 999500) return '1M';                  // 差一点点到 100 万:进到 1M
  if (tokens % 1024 === 0) return `${tokens / 1024}k`;
  if (tokens >= 100000) return `${Math.round(tokens / 1000)}k`;
  return String(tokens);
}
function smartCtx(id: string): number {
  const m = /\[([0-9]+(?:\.[0-9]+)?)([kKmM])\]/.exec(id);
  if (!m) return 0;
  const amount = Number(m[1]);
  if (!isFinite(amount) || amount <= 0) return 0;
  const unit = m[2].toLowerCase() === 'm' ? 1048576 : 1024;
  return Math.round(amount * unit);
}

// ── 左侧供应商列表 ───────────────────────────────────────────────
function renderProviders(): void {
  const box = $('provList');
  box.replaceChildren();
  const provs = state.providers;
  if (!provs.length) {
    const empty = document.createElement('p');
    empty.className = 'hint';
    empty.textContent = '还没有模型配置,点下方「添加」新建,或导入现有配置。';
    box.append(empty);
  }
  for (const p of provs) {
    const row = document.createElement('div');
    row.className = 'prov' + (p.name === selectedName && !creating ? ' sel' : '');
    row.setAttribute('role', 'option');
    row.setAttribute('aria-selected', String(p.name === selectedName && !creating));

    const tile = document.createElement('div');
    tile.className = 'tile' + (p.logo.blackPad ? ' pad' : '');
    if (p.logo.img) {
      const img = document.createElement('img');
      img.src = 'logos/' + p.logo.img;
      img.alt = '';
      tile.append(img);
    } else {
      tile.classList.add('noimg');
      tile.textContent = (p.name.trim().charAt(0) || '?').toUpperCase();
    }
    row.append(tile);

    const mid = document.createElement('div');
    mid.className = 'mid';
    const name = document.createElement('div');
    name.className = 'pname';
    name.textContent = p.name;
    name.title = p.name;
    mid.append(name);

    const line = document.createElement('div');
    line.className = 'pline';
    const model = document.createElement('span');
    model.className = 'pmodel';
    const eff = p.models.find(m => m.id === p.currentModel) || p.models.find(m => m.enabled) || p.models[0];
    model.textContent = eff ? eff.display : '';
    model.title = eff ? eff.id : '';
    line.append(model);
    if (eff) {
      const ctx = ctxBadge(eff.contextWindow);
      if (ctx) line.append(badge(ctx));
      if (eff.inImage) line.append(badge('视觉'));
    }
    mid.append(line);

    const st = document.createElement('div');
    st.className = 'pstate';
    st.textContent = p.stateLine;
    mid.append(st);
    row.append(mid);

    row.addEventListener('click', () => selectProvider(p.name));
    box.append(row);
  }
  // 保持选中项可见
  const sel = box.querySelector('.prov.sel');
  if (sel) (sel as HTMLElement).scrollIntoView({ block: 'nearest' });
}

const ICONS = {
  // 测连接:插头闪电
  test: '<svg viewBox="0 0 16 16"><path d="M9.5 1.5L4 9h3l-1 5.5L12 7H9l.5-5.5z" fill="none" stroke="currentColor" stroke-width="1.3" stroke-linejoin="round"/></svg>',
  // 编辑:铅笔
  edit: '<svg viewBox="0 0 16 16"><path d="M10.5 2.5l3 3L5 14H2v-3l8.5-8.5z" fill="none" stroke="currentColor" stroke-width="1.3" stroke-linejoin="round"/><path d="M9 4l3 3" fill="none" stroke="currentColor" stroke-width="1.3"/></svg>',
  // 删除:垃圾桶
  del: '<svg viewBox="0 0 16 16"><path d="M2.5 4h11M6 4V2.5h4V4M4 4l.7 9.5h6.6L12 4" fill="none" stroke="currentColor" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"/></svg>',
};
function iconBtn(kind: string, title: string, cls = ''): HTMLButtonElement {
  const b = document.createElement('button');
  b.className = 'iconbtn' + (cls ? ' ' + cls : '');
  b.title = title;
  b.innerHTML = (ICONS as Record<string, string>)[kind] || '';
  return b;
}
function badge(text: string, extra?: string): HTMLElement {
  const b = document.createElement('span');
  b.className = 'badge' + (extra ? ' ' + extra : '');
  b.textContent = text;
  return b;
}

// ── 右侧表单 ─────────────────────────────────────────────────────
function fillEditor(p: CfgProvider | null): void {
  creating = !p;
  selectedName = p ? p.name : '';
  ($('fName') as HTMLInputElement).value = p ? p.name : '';
  ($('fUrl') as HTMLInputElement).value = p ? p.baseUrl : '';
  ($('fProto') as HTMLSelectElement).value = p ? p.protocol : 'anthropic';
  ($('fKey') as HTMLInputElement).value = p ? p.apiKey : '';
  keyVisible = false;
  ($('fKey') as HTMLInputElement).type = 'password';
  $('btnEye').textContent = '显示';
  workModels = (p ? p.models : []).map(m => ({
    id: m.id, enabled: m.enabled, contextWindow: m.contextWindow, maxOutput: m.maxOutput,
    smartConfig: m.smartConfig, thinkLevels: m.thinkLevels.slice(),
    inImage: m.inImage, inVideo: m.inVideo, inPdf: m.inPdf,
    capStructured: m.capStructured, capSearch: m.capSearch, capSystem: m.capSystem,
  }));
  workCurrentModel = p ? p.currentModel : '';
  $('fromLabel').textContent = p
    ? (p.from ? `来源:${p.from}(副本,不影响原配置)` : '来源:手动添加')
    : '新建模型配置';
  renderModelRows();
  renderProviders();
}

function selectProvider(name: string): void {
  const p = state.providers.find(x => x.name === name);
  if (!p) return;
  fillEditor(p);
}

function renderModelRows(): void {
  const box = $('modelRows');
  box.replaceChildren();
  if (!workModels.length) {
    const hint = document.createElement('p');
    hint.className = 'hint';
    hint.textContent = '还没有模型,点右上「+ 添加模型」。';
    box.append(hint);
    return;
  }
  workModels.forEach((m, i) => {
    const row = document.createElement('div');
    row.className = 'mrow-item';
    row.draggable = true;
    row.dataset.idx = String(i);
    row.title = '';
    row.addEventListener('dragstart', (e) => {
      dragRow = row;
      row.classList.add('dragging');
      if (e.dataTransfer) {
        e.dataTransfer.effectAllowed = 'move';
        e.dataTransfer.setData('text/plain', m.id);
      }
    });
    row.addEventListener('dragover', (e) => {
      if (!dragRow || dragRow === row) return;
      e.preventDefault();
      const r = row.getBoundingClientRect();
      const after = e.clientY > r.top + r.height / 2;
      box.insertBefore(dragRow, after ? row.nextSibling : row);
    });
    row.addEventListener('dragend', () => {
      row.classList.remove('dragging');
      dragRow = null;
      // DOM 顺序 = 新顺序:按原始索引重排工作副本,然后整表重建(刷新闭包索引)
      const order: number[] = [];
      box.querySelectorAll('.mrow-item').forEach((el) => {
        const k = Number((el as HTMLElement).dataset.idx);
        if (!isNaN(k) && k < workModels.length) order.push(k);
      });
      if (order.length === workModels.length) {
        workModels = order.map((k) => workModels[k]);
        renderModelRows();
      }
    });
    const name = document.createElement('span');
    name.className = 'mname';
    name.textContent = stripCtx(m.id) || '(未命名)';
    name.title = m.id;
    row.append(name);
    const ctx = ctxBadge(m.contextWindow);
    if (ctx) row.append(badge(ctx, 'outline'));
    if (m.inImage) row.append(badge('视觉', 'outline'));
    const providerActive = !!state.providers.find((x) => x.name === selectedName && x.current);
    if (providerActive && m.id === workCurrentModel) row.append(badge('当前', 'outline cur'));

    const grow = document.createElement('span');
    grow.className = 'grow';
    row.append(grow);

    const test = iconBtn('test', '测试连接(用当前表单参数)');
    test.addEventListener('click', (e) => {
      e.stopPropagation();
      setStatus(`正在测试 ${stripCtx(m.id)} …`);
      post({ t: 'cfg', op: 'test', provider: editorPayload(), model: m.id });
    });
    row.append(test);

    const edit = iconBtn('edit', '编辑该模型(上下文/回复上限/思考档位等)');
    edit.addEventListener('click', (e) => { e.stopPropagation(); openModelModal(i); });
    row.append(edit);

    const del = iconBtn('del', '删除该模型', 'danger');
    del.addEventListener('click', (e) => {
      e.stopPropagation();
      const mid = m.id;
      askConfirm(`删除模型「${stripCtx(mid)}」?`, '删除', true, () => {
        workModels.splice(i, 1);
        if (workCurrentModel === mid)
          workCurrentModel = workModels.length ? workModels[0].id : '';
        renderModelRows();
      });
    });
    row.append(del);

    // 启用开关(圆角拨动开关)
    const tgl = document.createElement('label');
    tgl.className = 'toggle';
    tgl.title = '启用/停用该模型(停用后不出现在切换列表)';
    const cb = document.createElement('input');
    cb.type = 'checkbox';
    cb.checked = m.enabled;
    cb.addEventListener('change', () => { workModels[i].enabled = cb.checked; });
    const track = document.createElement('span');
    tgl.append(cb, track);
    row.append(tgl);
    box.append(row);
  });
}

// ── 模型编辑弹窗 ─────────────────────────────────────────────────
function openModelModal(index: number): void {
  ($('noticeMask') as HTMLElement).hidden = true;
  ($('confirmMask') as HTMLElement).hidden = true;   // 互斥:先关删除确认
  editingIndex = index;
  const src: WorkModel = index >= 0 ? workModels[index] : {
    id: '', enabled: true, contextWindow: 0, maxOutput: 0, smartConfig: true,
    thinkLevels: ['low', 'high'], inImage: false, inVideo: false, inPdf: false,
    capStructured: false, capSearch: false, capSystem: false,
  };
  editingDraft = JSON.parse(JSON.stringify(src));
  editingOpen = JSON.parse(JSON.stringify(src));
  $('mTitle').textContent = index >= 0 ? '编辑模型配置' : '添加模型';
  syncModal();
  if (editingDraft.smartConfig && editingDraft.id) applySmartToDraft();
  ($('modalMask') as HTMLElement).hidden = false;
}
function closeModelModal(): void {
  ($('modalMask') as HTMLElement).hidden = true;
  editingDraft = null;
  editingOpen = null;
}
function syncModal(): void {
  const d = editingDraft!;
  ($('mId') as HTMLInputElement).value = d.id;
  ($('mSmart') as HTMLInputElement).checked = d.smartConfig;
  ($('mCtx') as HTMLInputElement).value = d.contextWindow ? String(d.contextWindow) : '';
  ($('mOut') as HTMLInputElement).value = d.smartConfig ? '' : (d.maxOutput ? String(d.maxOutput) : '');
  ($('mCtx') as HTMLInputElement).disabled = d.smartConfig;
  ($('mOut') as HTMLInputElement).disabled = d.smartConfig;
  ($('mInImage') as HTMLInputElement).checked = d.inImage;
  ($('mInVideo') as HTMLInputElement).checked = d.inVideo;
  ($('mInPdf') as HTMLInputElement).checked = d.inPdf;
  ($('mCapStructured') as HTMLInputElement).checked = d.capStructured;
  ($('mCapSearch') as HTMLInputElement).checked = d.capSearch;
  ($('mCapSystem') as HTMLInputElement).checked = d.capSystem;
  renderChips();
}
function renderChips(): void {
  const box = $('mChips');
  box.replaceChildren();
  for (const lv of editingDraft!.thinkLevels) {
    const chip = document.createElement('span');
    chip.className = 'chip';
    chip.draggable = true;
    chip.title = '拖动可调整顺序 · 点击移除该档位';
    chip.dataset.lv = lv;
    chip.textContent = lv;
    const rm = document.createElement('span');
    rm.className = 'rm';
    rm.textContent = '×';
    chip.append(rm);

    chip.addEventListener('dragstart', (e) => {
      dragChip = chip;
      dragMoved = false;
      chip.classList.add('dragging');
      if (e.dataTransfer) {
        e.dataTransfer.effectAllowed = 'move';
        e.dataTransfer.setData('text/plain', lv);
      }
    });
    chip.addEventListener('dragover', (e) => {
      // 拖到本 chip 上:按指针在左/右半区实时插入换位
      if (!dragChip || dragChip === chip) return;
      e.preventDefault();
      const r = chip.getBoundingClientRect();
      const after = e.clientX > r.left + r.width / 2;
      box.insertBefore(dragChip, after ? chip.nextSibling : chip);
      dragMoved = true;
    });
    chip.addEventListener('dragend', () => {
      chip.classList.remove('dragging');
      dragChip = null;
      // DOM 顺序 = 新顺序:同步回草稿
      const order: string[] = [];
      box.querySelectorAll('.chip').forEach((el) => {
        const v = (el as HTMLElement).dataset.lv;
        if (v) order.push(v);
      });
      if (order.length === editingDraft!.thinkLevels.length)
        editingDraft!.thinkLevels = order;
    });
    chip.addEventListener('click', () => {
      if (dragMoved) { dragMoved = false; return; }   // 拖动结束的误触忽略
      editingDraft!.thinkLevels = editingDraft!.thinkLevels.filter(x => x !== lv);
      renderChips();
    });
    box.append(chip);
  }
}
function saveModelModal(): void {
  const d = editingDraft!;
  const id = ($('mId') as HTMLInputElement).value.trim();
  if (!id) { notice('模型 ID 不能为空'); return; }
  for (let j = 0; j < workModels.length; ++j) {
    if (j !== editingIndex && workModels[j].id === id) { notice(`模型已存在:${id}`); return; }
  }
  d.id = id;
  d.smartConfig = ($('mSmart') as HTMLInputElement).checked;
  d.contextWindow = d.smartConfig ? smartCtx(id) : Math.max(0, Number(($('mCtx') as HTMLInputElement).value) || 0);
  d.maxOutput = d.smartConfig ? 0 : Math.max(0, Number(($('mOut') as HTMLInputElement).value) || 0);
  d.inImage = ($('mInImage') as HTMLInputElement).checked;
  d.inVideo = ($('mInVideo') as HTMLInputElement).checked;
  d.inPdf = ($('mInPdf') as HTMLInputElement).checked;
  d.capStructured = ($('mCapStructured') as HTMLInputElement).checked;
  d.capSearch = ($('mCapSearch') as HTMLInputElement).checked;
  d.capSystem = ($('mCapSystem') as HTMLInputElement).checked;
  if (!d.thinkLevels.length) d.thinkLevels = ['low', 'high'];
  const oldId = editingIndex >= 0 ? workModels[editingIndex].id : '';
  if (editingIndex >= 0) workModels[editingIndex] = d;
  else {
    workModels.push(d);
    if (!workCurrentModel) workCurrentModel = d.id;
  }
  if (oldId && workCurrentModel === oldId) workCurrentModel = d.id;
  closeModelModal();
  renderModelRows();
  // 已有供应商:模型配置直接保存落库(新建供应商时仍等外层"保存"创建)
  if (!creating && selectedName) post({ t: 'cfg', op: 'save', creating: false,
                                        originalName: selectedName, provider: editorPayload() });
}

// ── 保存 / 设为当前 / 删除 / 导入 ────────────────────────────────
function editorPayload(): Record<string, unknown> {
  return {
    name: ($('fName') as HTMLInputElement).value.trim(),
    baseUrl: ($('fUrl') as HTMLInputElement).value.trim(),
    protocol: ($('fProto') as HTMLSelectElement).value,
    apiKey: ($('fKey') as HTMLInputElement).value.trim(),
    models: workModels,
    currentModel: workCurrentModel,
  };
}
function cmdSave(setCurrent: boolean): void {
  post({ t: 'cfg', op: setCurrent ? 'setCurrent' : 'save',
         creating, originalName: creating ? '' : selectedName, provider: editorPayload() });
}
function notice(text: string): void {
  ($('noticeText') as HTMLElement).textContent = text;
  ($('noticeMask') as HTMLElement).hidden = false;
}
function askConfirm(text: string, okLabel: string, danger: boolean, cb: () => void): void {
  ($('noticeMask') as HTMLElement).hidden = true;
  ($('confirmText') as HTMLElement).textContent = text;
  const ok = $('confirmOk');
  ok.textContent = okLabel;
  ok.className = danger ? 'danger' : 'primary';
  confirmCb = cb;
  ($('modalMask') as HTMLElement).hidden = true;      // 互斥:先关模型编辑
  ($('confirmMask') as HTMLElement).hidden = false;
}
function askDelete(): void {
  if (creating || !selectedName) {
    setStatus('没有可删除的条目', true);
    return;
  }
  const name = selectedName;
  askConfirm(`删除「${name}」?只影响 Mswrite 的 AI 助手。`, '删除', true,
    () => post({ t: 'cfg', op: 'delete', name }));
}

function setStatus(text: string, error = false): void {
  const el = $('status');
  el.textContent = text;
  el.className = 'hint status ' + (error ? 'err' : 'ok');
}

// ── 绑定 ────────────────────────────────────────────────────────
function bind(): void {
  $('btnAdd').addEventListener('click', () => { fillEditor(null); ($('fName') as HTMLInputElement).focus(); });
  $('btnImportMs').addEventListener('click', () => post({ t: 'cfg', op: 'importMs' }));
  $('btnImportCc').addEventListener('click', () => post({ t: 'cfg', op: 'importCc' }));
  $('btnEye').addEventListener('click', () => {
    keyVisible = !keyVisible;
    ($('fKey') as HTMLInputElement).type = keyVisible ? 'text' : 'password';
    $('btnEye').textContent = keyVisible ? '隐藏' : '显示';
  });
  $('btnAddModel').addEventListener('click', () => openModelModal(-1));
  $('btnSave').addEventListener('click', () => cmdSave(false));
  $('btnCurrent').addEventListener('click', () => cmdSave(true));
  $('btnDel').addEventListener('click', askDelete);
  $('btnDone').addEventListener('click', () => post({ t: 'cfg', op: 'close' }));

  ($('autoCc') as HTMLInputElement).addEventListener('change', (e) => {
    const on = (e.target as HTMLInputElement).checked;
    post({ t: 'cfg', op: 'autoCc', on });
  });
  ($('ccApp') as HTMLSelectElement).addEventListener('change', (e) => {
    post({ t: 'cfg', op: 'ccApp', app: (e.target as HTMLSelectElement).value });
  });
  ($('streamWrite') as HTMLInputElement).addEventListener('change', (e) => {
    post({ t: 'cfg', op: 'streamWrite', on: (e.target as HTMLInputElement).checked });
  });

  // 模型弹窗
  $('mClose').addEventListener('click', closeModelModal);
  $('mCancel').addEventListener('click', closeModelModal);
  $('mSave').addEventListener('click', saveModelModal);
  $('mReset').addEventListener('click', () => {
    editingDraft = JSON.parse(JSON.stringify(editingOpen!));
    syncModal();
  });
  ($('mSmart') as HTMLInputElement).addEventListener('change', (e) => {
    editingDraft!.smartConfig = (e.target as HTMLInputElement).checked;
    if (editingDraft!.smartConfig) applySmartToDraft(); else syncModal();
  });
  ($('mId') as HTMLInputElement).addEventListener('input', () => {
    editingDraft!.id = ($('mId') as HTMLInputElement).value.trim();
    if (editingDraft!.smartConfig) applySmartToDraft();
  });
  $('mChipAdd').addEventListener('click', () => {
    const inp = $('mChipInput') as HTMLInputElement;
    const v = inp.value.trim();
    if (v && !editingDraft!.thinkLevels.includes(v)) {
      editingDraft!.thinkLevels = editingDraft!.thinkLevels.concat(v);
      renderChips();
    }
    inp.value = '';
  });
  ($('mChipInput') as HTMLInputElement).addEventListener('keydown', (e) => {
    if (e.key === 'Enter') $('mChipAdd').click();
  });
  ($('modalMask') as HTMLElement).addEventListener('mousedown', (e) => {
    if (e.target === $('modalMask')) closeModelModal();
  });

  // 删除确认
  $('confirmCancel').addEventListener('click', () => {
    ($('confirmMask') as HTMLElement).hidden = true;
  });
  $('confirmOk').addEventListener('click', () => {
    ($('confirmMask') as HTMLElement).hidden = true;
    const cb = confirmCb;
    confirmCb = null;
    if (cb) cb();
  });

  document.addEventListener('keydown', (e) => {
    if (e.key === 'Escape') {
      if (!($('modalMask') as HTMLElement).hidden) closeModelModal();
      else if (!($('confirmMask') as HTMLElement).hidden) ($('confirmMask') as HTMLElement).hidden = true;
      // notice 弹窗没有确定键绑定曾是死锁:Esc 与遮罩点击都能关掉
      else if (!($('noticeMask') as HTMLElement).hidden) ($('noticeMask') as HTMLElement).hidden = true;
    }
  });
  // notice「确定」按钮的关闭绑定:缺了它,校验提示一弹就再也关不掉,
  // 只能强关对话框丢掉全部未保存配置
  const noticeOkBtn = $('noticeOk') as HTMLButtonElement | null;
  if (noticeOkBtn)
    noticeOkBtn.addEventListener('click', () => { ($('noticeMask') as HTMLElement).hidden = true; });
  const noticeMaskEl = $('noticeMask') as HTMLElement;
  noticeMaskEl.addEventListener('mousedown', (e) => {
    if (e.target === noticeMaskEl) noticeMaskEl.hidden = true;
  });
}

// ── C++ → 页面 ──────────────────────────────────────────────────
(window as any).mscfg = {
  apply(next: CfgState) {
    const prevSel = selectedName;
    const prevCreating = creating;
    // 表单是否有未保存的编辑:有就只更新数据/状态,不回填编辑器 ——
    // 老实现每次 C++ 推送(测试连接结果、切开关)都无条件 fillEditor,
    // 用户刚输入未保存的 Key 一测就被回滚成旧值,再点保存存进旧 Key
    const dirtyForm = prevCreating || (() => {
      try {
        const cur = editorPayload();
        const saved = state.providers.find(x => x.name === prevSel);
        if (!saved) return true;   // 新建或已被外部删除:一律视为有编辑
        return JSON.stringify(cur) !== JSON.stringify({
          name: saved.name, baseUrl: saved.baseUrl, protocol: saved.protocol,
          apiKey: saved.apiKey, models: saved.models, currentModel: saved.currentModel,
        });
      } catch { return true; }
    })();
    state = next;
    if (next.catalog) applyCatalog(next.catalog);
    document.documentElement.setAttribute('data-theme', next.theme || 'light');
    if (!dirtyForm) {
      const keepName = prevCreating ? '' : prevSel;
      const target = next.providers.find(p => p.name === keepName) || next.providers[0] || null;
      fillEditor(target);
    } else if (!creating) {
      // 有未保存编辑:保持当前表单,但若当前供应商已被外部删掉,
      // 留着会指向不存在的条目 —— 回退到第一条并说明清楚
      const stillThere = next.providers.some(p => p.name === prevSel);
      if (!stillThere) {
        setStatus('当前配置已被删除,表单已重置', true);
        fillEditor(next.providers[0] || null);
      }
    }
    ($('autoCc') as HTMLInputElement).checked = next.settings.autoCc;
    ($('ccApp') as HTMLSelectElement).value = next.settings.ccApp;
    ($('streamWrite') as HTMLInputElement).checked = next.settings.streamWrite;
    $('pathHint').textContent = '保存到 ' + next.settings.filePath;
    if (next.status.text) setStatus(next.status.text, next.status.error);
    else if (!dirtyForm) setStatus('');
  },
};

bind();
