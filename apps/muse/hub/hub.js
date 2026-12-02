const bridge = window.muse;
const gallery = document.querySelector('#gallery');
const settingsTitle = document.querySelector('#settings-wallpaper-name');
const resetButton = document.querySelector('#reset-settings');
const packageCount = document.querySelector('#package-count');
const settings = document.querySelector('#settings-content');
const settingsPanel = document.querySelector('#settings');
const status = document.querySelector('#status');
const appSettingsBack = document.querySelector('#app-settings-back');
const captureMode = document.querySelector('#capture-mode');
const pauseOnFullscreen = document.querySelector('#pause-on-fullscreen');
const loginStartup = document.querySelector('#login-startup');
const loginStartupStatus = document.querySelector('#login-startup-status');
const captureStatus = document.querySelector('#capture-status');
const audioStatus = document.querySelector('#audio-status');
const mediaStatus = document.querySelector('#media-status');
const sort = document.querySelector('#wallpaper-sort');
const search = document.querySelector('#wallpaper-search');
const collator = new Intl.Collator('zh-CN', {numeric: true});
const currentWallpaper = document.querySelector('#current-wallpaper');
const currentCard = document.querySelector('#current-card');
const widgetArea = document.querySelector('#widget-area');
const widgetCount = document.querySelector('#widget-count');
const widgetActive = document.querySelector('#widget-active');
const widgetHomeStatus = document.querySelector('#widget-home-status');
const widgetStatus = document.querySelector('#widget-status');
const widgetToggle = document.querySelector('#widget-toggle');
const libraryPanel = document.querySelector('#library-panel');
const libraryTabs = [...document.querySelectorAll('[data-library]')];
const detail = document.querySelector('#wallpaper-detail');
const panels = ['wallpapers', 'details', 'settings', 'app-settings'];
let state = { packages: [], selected: '', values: {} };
let widgetCatalog = { packages: [], active: [], limit: 4, status: '' };
const libraryFilters = { wallpapers: { term: '', order: 'name' }, widgets: { term: '', order: 'name' } };
let library = 'wallpapers';
let inspected = '';
let settingsWidgetId = '';
let settingsLauncher;
let currentPanel = 'wallpapers';
let appSettingsReturnPanel = 'wallpapers';
const collapsedGroups = new Set();
let conditionalRows = [];
let settingGroups = [];
window.addEventListener('keydown', event => {
  if (event.altKey && event.code === 'KeyT' && !event.repeat) {
    event.preventDefault();
    bridge.postMessage({type: 'theme', light: document.documentElement.dataset.theme !== 'light'});
  }
});

function element(tag, className, label) {
  const node = document.createElement(tag);
  if (className) node.className = className;
  if (label) node.textContent = label;
  return node;
}

function coverFor(item, widget = false) {
  const fallback = widget ? '♫' : item.name;
  const cover = element('span', widget ? 'cover widget-cover' : 'cover', fallback);
  cover.setAttribute('aria-hidden', 'true');
  if (item.cover) {
    const image = element('img');
    image.alt = '';
    image.loading = 'lazy';
    image.addEventListener('error', () => { cover.textContent = fallback; });
    image.src = item.cover;
    cover.replaceChildren(image);
  }
  return cover;
}

function makeActiveWidget(item) {
  const card = element('button', 'widget-item');
  card.type = 'button';
  card.dataset.widget = item.id;
  card.setAttribute('aria-label', item.name + '设置');
  const thumbnail = coverFor(item, true);
  thumbnail.classList.add('widget-miniature');
  card.append(thumbnail, element('strong', 'widget-name', item.name));
  card.addEventListener('click', () => openSettings(item.id, card));
  return card;
}

function renderWidgets(data) {
  widgetCatalog = data;
  for (const item of widgetCatalog.packages) {
    item.settings ??= [];
    item.values ??= {};
  }
  const installed = new Map(data.packages.map(item => [item.id, item]));
  const visible = data.active.map(id => installed.get(id)).filter(Boolean);
  widgetArea.hidden = !data.packages.length;
  widgetCount.textContent = visible.length + ' / ' + data.limit;
  widgetActive.replaceChildren(...visible.map(makeActiveWidget));
  if (!visible.length) widgetActive.append(element('p', 'widget-empty', '暂无激活的挂件'));
  widgetHomeStatus.textContent = data.status || '';
  widgetHomeStatus.hidden = !data.status;
  if (library === 'widgets') renderGallery();
  if (settingsWidgetId) renderSettings();
}

function showPanel(panel) {
  if (currentPanel !== panel) {
    currentPanel = panel;
    window.scrollTo(0, 0);
  }
  for (const id of panels) document.getElementById(id).hidden = id !== panel;
  updateWorkspaceHeading();
}

function updateWorkspaceHeading() {
  const widget = currentPanel === 'settings' ? Boolean(settingsWidgetId) : library === 'widgets';
  const heading = document.querySelector('.page-heading');
  heading.hidden = currentPanel !== 'wallpapers';
  if (!heading.hidden) {
    document.querySelector('#page-title').textContent = widget ? '桌面挂件' : '壁纸库';
    document.querySelector('#page-subtitle').textContent = widget ? '小小的挂件，刚刚好的陪伴' : '让声音成为桌面的风景';
  }
  bridge.postMessage({type: 'navigation', library: widget ? 'widgets' : 'wallpapers'});
}

function openSettings(widgetId = '', launcher) {
  settingsWidgetId = widgetId;
  settingsLauncher = launcher;
  renderSettings();
  showPanel('settings');
  settingsPanel.querySelector('[data-back]').focus();
}

function openAppSettings() {
  if (currentPanel !== 'app-settings') appSettingsReturnPanel = currentPanel;
  showPanel('app-settings');
  bridge.postMessage({type: 'getLoginStartup'});
  appSettingsBack.focus();
}

function makeCard(item, featured = false, widget = false) {
  const card = element('button', 'card');
  card.type = 'button';
  const current = !widget && item.id === state.selected;
  card.classList.toggle('is-current', current && !featured);
  card.dataset[widget ? 'widget' : 'package'] = item.id;
  card.setAttribute('aria-label', current || widget ? item.name + '设置' : item.name);
  const label = element('span', 'card-name');
  label.append(element('strong', '', item.name));
  if (current) label.append(element('small', '', featured ? '设置' : '使用中'));
  if (widget && widgetCatalog.active.includes(item.id)) label.append(element('small', '', '已启用'));
  card.append(coverFor(item, widget), label);
  card.addEventListener('click', () => {
    if (current || widget) {
      openSettings(widget ? item.id : '', card);
    } else {
      inspected = item.id;
      renderDetail();
      showPanel('details');
      document.querySelector('#details [data-back]').focus();
    }
  });
  return card;
}

function renderGallery() {
  gallery.replaceChildren();
  const widgets = library === 'widgets';
  const label = widgets ? '挂件' : '壁纸';
  const term = search.value.trim().toLocaleLowerCase();
  const items = (widgets ? widgetCatalog.packages : state.packages).filter(item =>
    (item.name + ' ' + item.id).toLocaleLowerCase().includes(term));
  items.sort((a, b) => (sort.value === 'reverse' ? -1 : 1) * collator.compare(a.name, b.name));
  packageCount.textContent = items.length + ' 个' + label;
  if (!items.length) gallery.append(element('p', 'empty', term ? '没有匹配的' + label : '暂无' + label));
  for (const item of items) gallery.append(makeCard(item, false, widgets));
}

function selectLibrary(next) {
  if (next === library) return;
  libraryFilters[library] = {term: search.value, order: sort.value};
  library = next;
  document.querySelector('#library-title').textContent = library === 'widgets' ? '我的挂件' : '我的壁纸';
  search.value = libraryFilters[library].term;
  sort.value = libraryFilters[library].order;
  const queryLabel = library === 'widgets' ? '搜索挂件' : '搜索壁纸';
  search.placeholder = queryLabel;
  search.setAttribute('aria-label', queryLabel);
  for (const tab of libraryTabs) {
    const selected = tab.dataset.library === library;
    tab.tabIndex = selected ? 0 : -1;
    tab.setAttribute('aria-selected', String(selected));
    if (selected) libraryPanel.setAttribute('aria-labelledby', tab.id);
  }
  renderGallery();
  updateWorkspaceHeading();
}

function renderDetail() {
  detail.replaceChildren();
  const item = state.packages.find(candidate => candidate.id === inspected);
  if (!item || item.id === state.selected) return;
  const heading = element('div', 'wallpaper-detail-heading');
  const identity = element('div', 'wallpaper-identity');
  identity.append(element('h1', 'settings-title', item.name));
  const metadata = element('p', 'wallpaper-metadata');
  metadata.append(element('span', '', item.id));
  if (item.version) metadata.append(element('span', '', '版本 ' + item.version));
  identity.append(metadata);
  const apply = element('button', 'action', '应用壁纸');
  apply.addEventListener('click', () => {
    apply.disabled = true;
    bridge.postMessage({type: 'select', id: item.id});
  });
  heading.append(identity, apply);
  detail.append(heading, coverFor(item));
}

function renderSettingColumns() {
  const rows = settingGroups.map(({controls}) => controls.querySelectorAll('.field').length + 1);
  const midpoint = rows.reduce((sum, count) => sum + count, 0) / 2;
  let split = 1;
  let count = rows[0];
  while (split < rows.length - 1 && Math.abs(midpoint - count - rows[split]) < Math.abs(midpoint - count)) {
    count += rows[split];
    split += 1;
  }
  for (const groups of [settingGroups.slice(0, split), settingGroups.slice(split)]) {
    if (!groups.length) continue;
    const column = element('div', 'settings-column');
    column.append(...groups.map(({section}) => section));
    settings.append(column);
  }
}

function updateSettingNotices() {
  const widget = Boolean(settingsWidgetId);
  audioStatus.hidden = widget || !audioStatus.textContent;
  mediaStatus.hidden = widget || !mediaStatus.textContent;
  const full = widget && !widgetCatalog.active.includes(settingsWidgetId) && widgetCatalog.active.length >= widgetCatalog.limit;
  widgetStatus.textContent = widgetCatalog.status || (full ? '最多同时启用四个挂件，请先关闭一个。' : '');
  widgetStatus.hidden = !widget || !widgetStatus.textContent;
}

function renderSettings() {
  settings.replaceChildren();
  conditionalRows = [];
  settingGroups = [];
  const widget = Boolean(settingsWidgetId);
  const viewed = widget ? widgetCatalog.packages.find(item => item.id === settingsWidgetId) :
    state.packages.find(item => item.id === state.selected);
  const values = widget ? viewed?.values : state.values;
  const panelName = widget ? '挂件设置' : '壁纸设置';
  settingsPanel.setAttribute('aria-label', panelName);
  settingsTitle.textContent = viewed?.name ?? panelName;
  settingsTitle.title = viewed?.name ?? '';
  resetButton.hidden = !viewed?.settings.length;
  const enabled = widgetCatalog.active.includes(settingsWidgetId);
  widgetToggle.hidden = !widget || !viewed;
  widgetToggle.textContent = enabled ? '关闭挂件' : '启用挂件';
  widgetToggle.dataset.enabled = String(enabled);
  widgetToggle.disabled = !enabled && widgetCatalog.active.length >= widgetCatalog.limit;
  updateSettingNotices();
  if (!viewed) {
    settings.append(element('p', 'empty', widget ? '此挂件已不可用。' : '请先在浏览中应用壁纸。'));
  } else if (!viewed.settings.length) {
    settings.append(element('p', 'empty', widget ? '此挂件没有可调设置。' : '此壁纸没有可调设置。'));
  } else {
    const sections = new Map();
    const tree = window.museSettingsTree.plan(viewed.settings);
    function renderNode(node) {
      const {setting,children} = node;
      const row = element('div','setting-node');
      row.dataset.settingKey = setting.key;
      if (node.parent) row.dataset.settingParent = node.parent;
      row.append(createSetting(setting,viewed,values,widget));
      let branch;
      if (children.length) {
        row.classList.add('has-children');
        branch = element('div','setting-children');
        branch.id = 'setting-children-' + setting.key;
        branch.setAttribute('role','group');
        branch.setAttribute('aria-label',setting.label + '的相关参数');
        row.querySelector('[data-setting]').setAttribute('aria-controls',branch.id);
        for (const child of children) branch.append(renderNode(child));
        row.append(branch);
      }
      conditionalRows.push({row,conditions:setting.visibleWhen || {},branch});
      return row;
    }
    for (const node of tree.roots) {
      const setting = node.setting;
      const group = typeof setting.group === 'string' ? setting.group : '';
      if (!sections.has(group)) {
        const section = element(group ? 'details' : 'section', 'settings-section');
        if (group) {
          const collapseKey = (widget ? 'widget:' : 'wallpaper:') + group;
          section.open = !collapsedGroups.has(collapseKey);
          section.append(element('summary', '', group));
          section.addEventListener('toggle', () => {
            if (section.open) collapsedGroups.delete(collapseKey);
            else collapsedGroups.add(collapseKey);
          });
        }
        const controls = element('div', 'settings-controls');
        sections.set(group, controls);
        settingGroups.push({section, controls});
        section.append(controls);
      }
      sections.get(group).append(renderNode(node));
    }
    renderSettingColumns();
    updateVisibility(viewed, values);
  }
}

function renderWallpaperCatalog() {
  if (library === 'wallpapers') renderGallery();
  const viewed = state.packages.find(item => item.id === state.selected);
  currentWallpaper.hidden = !viewed;
  currentCard.replaceChildren();
  if (viewed) currentCard.append(makeCard(viewed, true));
  renderDetail();
  if (!settingsWidgetId) renderSettings();
}

function updateVisibility(item, values) {
  for (const {row, conditions} of conditionalRows) {
    row.hidden = !Object.entries(conditions).every(([key, allowed]) =>
      Array.isArray(allowed) ? allowed.includes(values[key]) : values[key] === allowed);
  }
  for (const {branch} of conditionalRows) {
    if (branch) branch.hidden = [...branch.children].every(row => row.hidden);
  }
  for (const {section, controls} of settingGroups) {
    section.hidden = [...controls.children].every(row => row.hidden);
  }
  resetButton.disabled = item.settings.every(setting => (values[setting.key] ?? setting.default) === setting.default);
}

function createSetting(setting, item, values, widget) {
  const field = element('div', 'field');
  const label = element('label', 'field-label', setting.label);
  const value = values[setting.key] ?? setting.default;
  const controls = element('span', 'control');
  const input = element(setting.type === 'select' ? 'select' : 'input');
  input.dataset.setting = setting.key;
  input.id = 'setting-' + setting.key;
  label.htmlFor = input.id;
  if (setting.type === 'select') {
    for (const option of setting.options) input.add(new Option(option.label, option.value));
  } else if (setting.type === 'number') {
    input.type = 'range';
    input.min = setting.min;
    input.max = setting.max;
    input.step = setting.step;
  } else {
    input.type = setting.type === 'boolean' ? 'checkbox' : 'color';
  }
  if (setting.type === 'boolean') input.checked = value;
  else input.value = value;
  controls.append(input);
  function save(next) {
    values[setting.key] = next;
    updateVisibility(item, values);
    bridge.postMessage({type: widget ? 'widgetSetting' : 'setting', id: item.id, key: setting.key, value: next});
  }
  if (setting.type === 'number') {
    const exact = element('input', 'exact-value');
    exact.type = 'number';
    exact.setAttribute('aria-label', setting.label + '数值');
    exact.min = setting.min;
    exact.max = setting.max;
    exact.step = setting.step;
    controls.append(exact);
    const sync = () => {
      exact.value = input.value;
      const progress = 100 * (input.valueAsNumber - setting.min) / (setting.max - setting.min || 1);
      input.style.setProperty('--progress', progress + '%');
    };
    sync();
    input.addEventListener('input', () => { sync(); save(input.valueAsNumber); });
    exact.addEventListener('change', () => {
      if (Number.isFinite(exact.valueAsNumber)) {
        input.value = exact.value;
        save(input.valueAsNumber);
      }
      sync();
    });
    exact.addEventListener('keydown', event => { if (event.key === 'Enter') exact.blur(); });
  } else if (setting.type === 'color') {
    const swatch = element('output', 'hex-value', input.value.toUpperCase());
    controls.append(swatch);
    input.addEventListener('input', () => {
      swatch.textContent = input.value.toUpperCase();
      save(input.value);
    });
  } else {
    input.addEventListener('input', () => save(setting.type === 'boolean' ? input.checked : input.value));
  }
  field.append(label, controls);
  return field;
}

sort.addEventListener('change', renderGallery);
document.querySelector('#quick-settings').addEventListener('click', openAppSettings);
document.querySelector('#audio-settings-link').addEventListener('click', openAppSettings);
document.querySelector('#manage-widgets').addEventListener('click', () => {
  selectLibrary('widgets');
  showPanel('wallpapers');
});
search.addEventListener('input', renderGallery);
appSettingsBack.addEventListener('click', () => {
  const lostDetail = appSettingsReturnPanel === 'details' && (!inspected || inspected === state.selected);
  const panel = lostDetail ? 'wallpapers' : appSettingsReturnPanel;
  showPanel(panel);
  const focus = panel === 'wallpapers' ? libraryTabs.find(tab => tab.dataset.library === library) :
    document.querySelector(`#${panel} [data-back]`);
  focus?.focus();
});
captureMode.addEventListener('change', () => {
  bridge.postMessage({type: 'captureMode', mode: captureMode.value});
});
pauseOnFullscreen.addEventListener('change', () => {
  bridge.postMessage({type: 'pauseOnFullscreen', enabled: pauseOnFullscreen.checked});
});
loginStartup.addEventListener('change', () => {
  loginStartup.disabled = true;
  bridge.postMessage({type: 'loginStartup', enabled: loginStartup.checked});
});
for (const [index, tab] of libraryTabs.entries()) {
  tab.addEventListener('click', () => selectLibrary(tab.dataset.library));
  tab.addEventListener('keydown', event => {
    const adjacent = (index + 1) % libraryTabs.length;
    const next = {ArrowLeft: adjacent, ArrowRight: adjacent, Home: 0, End: libraryTabs.length - 1}[event.key];
    if (next === undefined) return;
    event.preventDefault();
    selectLibrary(libraryTabs[next].dataset.library);
    libraryTabs[next].focus();
  });
}
widgetToggle.addEventListener('click', () => {
  const enabled = !widgetCatalog.active.includes(settingsWidgetId);
  widgetToggle.disabled = true;
  bridge.postMessage({type: 'widget', id: settingsWidgetId, enabled});
});
resetButton.addEventListener('click', () => {
  resetButton.disabled = true;
  bridge.postMessage(settingsWidgetId ?
    {type: 'resetWidgetSettings', id: settingsWidgetId} : {type: 'resetSettings', id: state.selected});
});
for (const back of document.querySelectorAll('[data-back]')) {
  back.addEventListener('click', () => {
    const widgetId = settingsWidgetId;
    const focusId = currentPanel === 'settings' ? state.selected : inspected;
    const launcher = settingsLauncher;
    settingsWidgetId = '';
    settingsLauncher = undefined;
    showPanel('wallpapers');
    const cards = document.querySelectorAll(widgetId ? '[data-widget]' : '[data-package]');
    const fallback = [...cards].find(card => widgetId ? card.dataset.widget === widgetId : card.dataset.package === focusId);
    const visibleLauncher = launcher?.isConnected ? launcher : fallback;
    (visibleLauncher ?? libraryTabs.find(tab => tab.dataset.library === library))?.focus();
  });
}
bridge.addEventListener('message', ({data}) => {
  if (data.type === 'catalog') {
    state = data;
    if (!state.packages.some(item => item.id === inspected)) {
      inspected = '';
    }
    const applied = currentPanel === 'details' && inspected && inspected === state.selected;
    if (currentPanel === 'details' && (!inspected || applied)) {
      showPanel('wallpapers');
    }
    renderWallpaperCatalog();
    if (applied) currentCard.firstElementChild?.focus();
  } else if (data.type === 'widgets') {
    renderWidgets(data);
  } else if (data.type === 'status') {
    status.textContent = data.text;
  } else if (data.type === 'loginStartup') {
    loginStartup.checked = data.enabled;
    loginStartup.disabled = !data.supported;
    loginStartupStatus.textContent = data.notice;
    loginStartupStatus.hidden = !data.notice;
  } else if (data.type === 'pauseOnFullscreen') {
    pauseOnFullscreen.checked = data.enabled;
    pauseOnFullscreen.disabled = false;
  } else if (data.type === 'captureMode') {
    captureMode.value = data.mode;
    captureMode.disabled = false;
    captureStatus.textContent = data.error ? '音频采集暂不可用 · ' + data.error : '';
    captureStatus.hidden = !data.error;
    const engine = document.querySelector('#engine-state');
    engine.dataset.error = String(Boolean(data.error));
    engine.querySelector('span').textContent = data.error ? '音频暂不可用' : '音频输入就绪';
    engine.title = data.error || (data.mode === 'mixed' ? '混合采集：输出 + 输入' : '系统输出');
  } else if (data.type === 'audioStatus') {
    audioStatus.textContent = data.text;
    updateSettingNotices();
  } else if (data.type === 'mediaStatus') {
    mediaStatus.textContent = data.text;
    updateSettingNotices();
  } else if (data.type === 'theme') {
    document.documentElement.dataset.theme = data.light ? 'light' : 'dark';
  } else if (data.type === 'navigate') {
    if (data.panel === 'app-settings') openAppSettings();
    else if (data.panel === 'settings') openSettings(typeof data.widgetId === 'string' ? data.widgetId : '');
    else {
      settingsWidgetId = '';
      settingsLauncher = undefined;
      selectLibrary(data.panel === 'widgets' ? 'widgets' : 'wallpapers');
      showPanel('wallpapers');
    }
  }
});
bridge.postMessage({type: 'ready'});
