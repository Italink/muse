if (window.__museInitialTheme && !document.documentElement.dataset.theme) {
  document.documentElement.dataset.theme = window.__museInitialTheme;
}
const bridge = window.muse;
const gallery = document.querySelector('#gallery');
const settingsTitle = document.querySelector('#settings-wallpaper-name');
const settingsMeta = document.querySelector('#settings-package-meta');
const resetButton = document.querySelector('#reset-settings');
const packageCount = document.querySelector('#package-count');
const settings = document.querySelector('#settings-content');
const settingsPanel = document.querySelector('#settings');
const settingsTools = document.querySelector('#settings-tools');
const settingsSearch = document.querySelector('#settings-search');
const settingsModifiedBadge = document.querySelector('#settings-modified-badge');
const settingsToggleAll = document.querySelector('#settings-toggle-all');
const settingsSearchEmpty = document.querySelector('#settings-search-empty');
const widgetEditTip = document.querySelector('#widget-edit-tip');
const status = document.querySelector('#status');
const pauseToggle = document.querySelector('#wallpaper-pause-toggle');
const pauseIcon = document.querySelector('#wallpaper-pause-icon');
const pauseLabel = document.querySelector('#wallpaper-pause-label');
const appSettingsBack = document.querySelector('#app-settings-back');
const pauseOnFullscreen = document.querySelector('#pause-on-fullscreen');
const loginStartup = document.querySelector('#login-startup');
const loginStartupNoticeRow = document.querySelector('#login-startup-notice-row');
const loginStartupStatus = document.querySelector('#login-startup-status');
const openStartupApps = document.querySelector('#open-startup-apps');
const audioStatus = document.querySelector('#audio-status');
const mediaStatus = document.querySelector('#media-status');
const themeLightButton = document.querySelector('#theme-light');
const themeDarkButton = document.querySelector('#theme-dark');
const mcpInfo = document.querySelector('#mcp-info');
const dataDirPath = document.querySelector('#data-dir-path');
const openDataDir = document.querySelector('#open-data-dir');
const reloadPackagesButton = document.querySelector('#reload-packages');
const audioCardLink = document.querySelector('#audio-settings-link');
const audioCardTitle = document.querySelector('#audio-card-title');
const audioCardSubtitle = document.querySelector('#audio-card-subtitle');
const audioAlertPill = document.querySelector('#audio-alert-pill');
const audioAlertText = document.querySelector('#audio-alert-text');
const manageWidgetsButton = document.querySelector('#manage-widgets');
const pageSymbolUse = document.querySelector('#page-symbol-use');
const libraryEmpty = document.querySelector('#library-empty');
const libraryEmptyTitle = document.querySelector('#library-empty-title');
const libraryEmptyDesc = document.querySelector('#library-empty-desc');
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
const compactNav = document.querySelector('#compact-nav');
const topTabs = [...document.querySelectorAll('#compact-nav [data-section]')];
const libraryTabs = [...document.querySelectorAll('#compact-nav [data-library]')];
const detail = document.querySelector('#wallpaper-detail');
const contextMenu = document.querySelector('#context-menu');
const hubToast = document.querySelector('#hub-toast');
const panels = ['wallpapers', 'audio-control', 'video-export', 'details', 'settings', 'app-settings'];

let lastCaptureError = '';
const audioConsole = window.museAudioConsoleInit?.(bridge, { onToast: showToast });
const exportWallpaperCover = document.querySelector('#export-wallpaper-cover');
const exportWallpaperName = document.querySelector('#export-wallpaper-name');
const exportWallpaperId = document.querySelector('#export-wallpaper-id');
const exportOpenWallpaperSettings = document.querySelector('#export-open-wallpaper-settings');
const exportEnvBanner = document.querySelector('#export-env-banner');
const exportAudioPath = document.querySelector('#export-audio-path');
const exportAudioMeta = document.querySelector('#export-audio-meta');
const exportPickAudio = document.querySelector('#export-pick-audio');
const exportOutputPath = document.querySelector('#export-output-path');
const exportOutputHint = document.querySelector('#export-output-hint');
const exportPickOutput = document.querySelector('#export-pick-output');
const exportResolution = document.querySelector('#export-resolution');
const exportCustomSizeChildren = document.querySelector('#export-custom-size-children');
const exportWidth = document.querySelector('#export-width');
const exportHeight = document.querySelector('#export-height');
const exportFpsPreset = document.querySelector('#export-fps-preset');
const exportCustomFpsChildren = document.querySelector('#export-custom-fps-children');
const exportFps = document.querySelector('#export-fps');
const exportAdvancedMeta = document.querySelector('#export-advanced-meta');
const exportTrimEnabled = document.querySelector('#export-trim-enabled');
const exportTrimChildren = document.querySelector('#export-trim-children');
const exportTrimStart = document.querySelector('#export-trim-start');
const exportTrimEnd = document.querySelector('#export-trim-end');
const exportAudioSource = document.querySelector('#export-audio-source');
const exportIncludeWidgets = document.querySelector('#export-include-widgets');
const exportWidgetHint = document.querySelector('#export-widget-hint');
const exportTrackEnabled = document.querySelector('#export-track-enabled');
const exportTrackChildren = document.querySelector('#export-track-children');
const exportTrackTitle = document.querySelector('#export-track-title');
const exportTrackArtist = document.querySelector('#export-track-artist');
const exportTrackAlbum = document.querySelector('#export-track-album');
const exportTrackCover = document.querySelector('#export-track-cover');
const exportPickCover = document.querySelector('#export-pick-cover');
const exportClearCover = document.querySelector('#export-clear-cover');
const exportTrackLyrics = document.querySelector('#export-track-lyrics');
const exportPickLyrics = document.querySelector('#export-pick-lyrics');
const exportClearLyrics = document.querySelector('#export-clear-lyrics');
const exportOverwriteConfirm = document.querySelector('#export-overwrite-confirm');
const exportOverwriteText = document.querySelector('#export-overwrite-text');
const exportOverwriteYes = document.querySelector('#export-overwrite-yes');
const exportOverwriteChange = document.querySelector('#export-overwrite-change');
const exportOverwriteNo = document.querySelector('#export-overwrite-no');
const exportMessage = document.querySelector('#export-message');
const exportProgressArea = document.querySelector('#export-progress-area');
const exportStageLabel = document.querySelector('#export-stage-label');
const exportEnginePill = document.querySelector('#export-engine-pill');
const exportStats = document.querySelector('#export-stats');
const exportProgressTrack = document.querySelector('.export-progress-track');
const exportProgressFill = document.querySelector('#export-progress-fill');
const exportResultDetail = document.querySelector('#export-result-detail');
const exportSummary = document.querySelector('#export-summary');
const exportOpenFile = document.querySelector('#export-open-file');
const exportRevealFile = document.querySelector('#export-reveal-file');
const exportCancel = document.querySelector('#export-cancel');
const exportCancelLabel = document.querySelector('#export-cancel-label');
const exportStart = document.querySelector('#export-start');

let state = { packages: [], selected: '', values: {} };
let widgetCatalog = { packages: [], active: [], topmost: {}, editing: '', limit: 4, status: '' };
const libraryFilters = { wallpapers: { term: '', order: 'name' }, widgets: { term: '', order: 'name' } };
let library = 'wallpapers';
let inspected = '';
let settingsWidgetId = '';
let settingsReturnPanel = 'wallpapers';
let settingsLauncher;
let appSettingsLauncher;
let contextMenuAnchor;
let toastTimer = 0;
let currentPanel = 'wallpapers';
let appSettingsReturnPanel = 'wallpapers';
const panelScrollY = new Map();
const collapsedGroups = new Set();
let conditionalRows = [];
let settingGroups = [];
let renderedSettingsSignature = '';
let renderedControlMap = new Map();
let resetConfirmTimer = 0;
let baseStatusText = '';
let playbackState = { paused: false, reason: 'none' };
let exportInfoState = { ffmpegAvailable: true, ffmpegError: '', stemsAvailable: false, wallpaperReady: false, wallpaperFrameClock: true };
let exportJobState = { hasJob: false, busy: false, job: null };
let exportAudioDuration = 0;
let pendingExportPayload = null;
let lastCompletedOutputPath = '';
let hostSystemFonts = [];

function populateFontSelect(select, setting, currentValue) {
  const activeVal = typeof currentValue === 'string' ? currentValue : (typeof setting.default === 'string' ? setting.default : '');
  const seen = new Set();
  select.replaceChildren();
  const presets = Array.isArray(setting.options) && setting.options.length
    ? setting.options
    : [{value: '', label: '默认字体'}];
  for (const option of presets) {
    const val = String(option.value ?? '');
    if (seen.has(val)) continue;
    seen.add(val);
    select.add(new Option(option.label || val || '默认字体', val));
  }
  const sysGroupFonts = hostSystemFonts.filter(name => !seen.has(name));
  if (sysGroupFonts.length) {
    const group = document.createElement('optgroup');
    group.label = `系统字体（${sysGroupFonts.length}）`;
    for (const name of sysGroupFonts) {
      seen.add(name);
      group.append(new Option(name, name));
    }
    select.append(group);
  }
  if (activeVal && !seen.has(activeVal)) {
    select.add(new Option(`${activeVal}（未安装）`, activeVal));
  }
  select.value = activeVal;
}

function sameSettingValue(setting, actual, expected) {
  const current = actual ?? setting.default;
  if (setting.type === 'color' && typeof current === 'string' && typeof expected === 'string') {
    return current.toLowerCase() === expected.toLowerCase();
  }
  return current === expected;
}

function createIcon(id, className = 'icon') {
  const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
  svg.setAttribute('class', className);
  svg.setAttribute('aria-hidden', 'true');
  const use = document.createElementNS('http://www.w3.org/2000/svg', 'use');
  use.setAttribute('href', '#' + id);
  svg.append(use);
  return svg;
}

function element(tag, className, label) {
  const node = document.createElement(tag);
  if (className) node.className = className;
  if (label) node.textContent = label;
  return node;
}

function toneForStatus(text) {
  if (!text) return 'info';
  if (/无法|失败|不可用|错误|超时/.test(text)) return 'error';
  if (/暂停|等待|禁用|最多|未匹配/.test(text)) return 'warning';
  if (/桌面壁纸|就绪/.test(text)) return 'ok';
  return 'info';
}

function renderStatusLine() {
  if (playbackState.paused) {
    status.textContent = playbackState.reason === 'fullscreen' ? '已暂停（全屏自动暂停）' : '已暂停（手动暂停）';
    status.dataset.tone = 'warning';
  } else {
    status.textContent = baseStatusText;
    status.dataset.tone = toneForStatus(baseStatusText);
  }
  const hasWallpaper = Boolean(state.packages.find(item => item.id === state.selected));
  pauseToggle.hidden = !hasWallpaper;
  pauseToggle.dataset.paused = String(playbackState.paused);
  pauseIcon.setAttribute('href', playbackState.paused ? '#icon-play' : '#icon-pause');
  pauseLabel.textContent = playbackState.paused ? '恢复' : '暂停';
  pauseToggle.title = playbackState.paused ? '恢复壁纸渲染' : '暂停壁纸渲染';
}

function coverFor(item, widget = false) {
  const cover = element('span', widget ? 'cover widget-cover' : 'cover');
  cover.setAttribute('aria-hidden', 'true');
  const setFallback = () => {
    cover.replaceChildren(createIcon(widget ? 'icon-audio' : 'icon-wall', 'icon cover-fallback-icon'));
  };
  if (item.cover) {
    const image = element('img');
    image.alt = '';
    image.loading = 'lazy';
    image.addEventListener('error', setFallback);
    image.src = item.cover;
    cover.replaceChildren(image);
  } else {
    setFallback();
  }
  return cover;
}

function showToast(message) {
  if (!message) return;
  if (toastTimer) clearTimeout(toastTimer);
  hubToast.textContent = message;
  hubToast.hidden = false;
  toastTimer = setTimeout(() => {
    hubToast.hidden = true;
    toastTimer = 0;
  }, 2400);
}

function closeContextMenu(restoreFocus = false) {
  if (contextMenu.hidden) return;
  contextMenu.hidden = true;
  contextMenu.replaceChildren();
  const anchor = contextMenuAnchor;
  contextMenuAnchor = undefined;
  if (restoreFocus && anchor?.isConnected) anchor.focus({preventScroll: true});
}

function openContextMenu(x, y, title, entries, anchor) {
  closeContextMenu(false);
  contextMenuAnchor = anchor;
  if (title) {
    const header = element('div', 'context-menu-header', title);
    header.title = title;
    contextMenu.append(header);
  }
  for (const entry of entries) {
    if (entry.separator) {
      const sep = element('div', 'context-menu-sep');
      sep.setAttribute('role', 'separator');
      contextMenu.append(sep);
      continue;
    }
    const btn = element('button', 'context-menu-item');
    btn.type = 'button';
    btn.setAttribute('role', 'menuitem');
    if (entry.primary) btn.classList.add('is-primary');
    if (entry.danger) btn.classList.add('is-danger');
    if (entry.disabled) btn.disabled = true;
    if (entry.id) btn.dataset.menuAction = entry.id;
    btn.append(createIcon(entry.icon), element('span', '', entry.label));
    btn.addEventListener('click', () => {
      closeContextMenu(false);
      entry.action();
    });
    contextMenu.append(btn);
  }
  contextMenu.hidden = false;
  const rect = contextMenu.getBoundingClientRect();
  const margin = 8;
  const maxX = Math.max(margin, window.innerWidth - rect.width - margin);
  const maxY = Math.max(margin, window.innerHeight - rect.height - margin);
  contextMenu.style.left = Math.min(Math.max(margin, x), maxX) + 'px';
  contextMenu.style.top = Math.min(Math.max(margin, y), maxY) + 'px';
  const firstEnabled = contextMenu.querySelector('.context-menu-item:not(:disabled)');
  firstEnabled?.focus({preventScroll: true});
}

function wallpaperContextEntries(item, anchor) {
  const isCurrent = item.id === state.selected;
  const entries = [];
  if (isCurrent) {
    entries.push({
      id: 'settings',
      icon: 'icon-settings',
      label: '打开壁纸设置',
      primary: true,
      action: () => openSettings('', anchor),
    });
    entries.push({
      id: 'pause',
      icon: playbackState.paused ? 'icon-play' : 'icon-pause',
      label: playbackState.paused ? '恢复壁纸' : '暂停壁纸',
      action: () => bridge.postMessage({type: 'togglePause'}),
    });
  } else {
    entries.push({
      id: 'apply',
      icon: 'icon-check',
      label: '应用壁纸',
      primary: true,
      action: () => {
        bridge.postMessage({type: 'select', id: item.id});
        showToast('已切换壁纸：' + item.name);
      },
    });
    entries.push({
      id: 'details',
      icon: 'icon-eye',
      label: '查看详情',
      action: () => {
        inspected = item.id;
        renderDetail();
        showPanel('details');
        focusHeading(detail.querySelector('h1'));
      },
    });
  }
  entries.push({separator: true});
  entries.push({
    id: 'open-dir',
    icon: 'icon-folder',
    label: '打开所在目录',
    action: () => bridge.postMessage({type: 'openPackageDirectory', kind: 'wallpaper', id: item.id}),
  });
  entries.push({
    id: 'copy-id',
    icon: 'icon-copy',
    label: '复制包 ID',
    action: () => {
      bridge.postMessage({type: 'copyPackageId', kind: 'wallpaper', id: item.id});
      showToast('已复制包 ID：' + item.id);
    },
  });
  return entries;
}

function widgetContextEntries(item, anchor) {
  const isActive = widgetCatalog.active.includes(item.id);
  const atLimit = !isActive && widgetCatalog.active.length >= widgetCatalog.limit;
  const isPinned = widgetCatalog.topmost?.[item.id] !== false;
  const isEditing = widgetCatalog.editing === item.id;
  const entries = [];
  if (isActive) {
    entries.push({
      id: 'settings',
      icon: 'icon-settings',
      label: '打开挂件设置',
      primary: true,
      action: () => openSettings(item.id, anchor),
    });
    entries.push({
      id: 'topmost',
      icon: 'icon-pin',
      label: isPinned ? '取消置顶' : '置顶显示',
      action: () => bridge.postMessage({type: 'widgetTopmost', id: item.id, pinned: !isPinned}),
    });
    entries.push({
      id: 'edit',
      icon: 'icon-edit',
      label: isEditing ? '退出编辑态' : '进入编辑态',
      action: () => bridge.postMessage({type: 'toggleWidgetEdit', id: item.id}),
    });
  } else {
    entries.push({
      id: 'enable',
      icon: 'icon-check',
      label: atLimit ? '启用挂件（已达上限）' : '启用挂件',
      primary: true,
      disabled: atLimit,
      action: () => {
        bridge.postMessage({type: 'widget', id: item.id, enabled: true});
        showToast('已启用挂件：' + item.name);
      },
    });
    entries.push({
      id: 'settings',
      icon: 'icon-settings',
      label: '打开挂件设置',
      action: () => openSettings(item.id, anchor),
    });
  }
  entries.push({separator: true});
  entries.push({
    id: 'open-dir',
    icon: 'icon-folder',
    label: '打开所在目录',
    action: () => bridge.postMessage({type: 'openPackageDirectory', kind: 'widget', id: item.id}),
  });
  entries.push({
    id: 'copy-id',
    icon: 'icon-copy',
    label: '复制包 ID',
    action: () => {
      bridge.postMessage({type: 'copyPackageId', kind: 'widget', id: item.id});
      showToast('已复制包 ID：' + item.id);
    },
  });
  if (isActive) {
    entries.push({separator: true});
    entries.push({
      id: 'disable',
      icon: 'icon-close',
      label: '关闭挂件',
      danger: true,
      action: () => {
        bridge.postMessage({type: 'widget', id: item.id, enabled: false});
        showToast('已关闭挂件：' + item.name);
      },
    });
  }
  return entries;
}

function browseContextEntries(anchor) {
  return [
    {
      id: 'reload',
      icon: 'icon-refresh',
      label: '重新扫描内容库',
      primary: true,
      action: () => {
        bridge.postMessage({type: 'reloadPackages'});
        showToast('正在重新扫描内容库…');
      },
    },
    {
      id: 'open-data-dir',
      icon: 'icon-folder',
      label: '打开本地内容目录',
      action: () => bridge.postMessage({type: 'openDataDirectory'}),
    },
    {separator: true},
    {
      id: 'switch-library',
      icon: library === 'widgets' ? 'icon-wall' : 'icon-widget',
      label: library === 'widgets' ? '切换到壁纸库' : '切换到桌面挂件',
      action: () => selectLibrary(library === 'widgets' ? 'wallpapers' : 'widgets'),
    },
  ];
}

function attachCardContextMenu(el, kind, item) {
  el.addEventListener('contextmenu', event => {
    event.preventDefault();
    event.stopPropagation();
    const rect = el.getBoundingClientRect();
    const x = event.clientX || (rect.left + 20);
    const y = event.clientY || (rect.top + 20);
    const entries = kind === 'widget' ? widgetContextEntries(item, el) : wallpaperContextEntries(item, el);
    openContextMenu(x, y, item.name, entries, el);
  });
}

function makeActiveWidget(item) {
  const card = element('button', 'widget-item');
  card.type = 'button';
  card.dataset.widget = item.id;
  card.title = item.name;
  card.setAttribute('aria-label', item.name + '，已启用，进入设置');
  const thumbnail = coverFor(item, true);
  thumbnail.classList.add('widget-miniature');
  const name = element('strong', 'widget-name', item.name);
  name.title = item.name;
  card.append(thumbnail, name);
  card.addEventListener('click', () => openSettings(item.id, card));
  attachCardContextMenu(card, 'widget', item);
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
  renderExportContext();
}

function showPanel(panel, restoreScroll = false) {
  closeContextMenu(false);
  if (currentPanel !== panel) {
    panelScrollY.set(currentPanel, window.scrollY);
    currentPanel = panel;
    window.scrollTo(0, restoreScroll ? (panelScrollY.get(panel) || 0) : 0);
  }
  for (const id of panels) document.getElementById(id).hidden = id !== panel;
  document.documentElement.classList.toggle('audio-console-active', panel === 'audio-control');
  audioConsole?.setVisible(panel === 'audio-control');
  if (audioAlertPill) audioAlertPill.hidden = !lastCaptureError || panel === 'audio-control';
  if (panel === 'video-export') {
    renderExportContext();
    bridge.postMessage({type: 'requestExportStatus'});
  }
  updateWorkspaceHeading();
}

function activeNavSection() {
  if (currentPanel === 'audio-control') return 'audio';
  if (currentPanel === 'video-export') return 'export';
  if (currentPanel === 'settings') {
    if (settingsWidgetId) return 'widgets';
    return settingsReturnPanel === 'video-export' ? 'export' : 'wallpapers';
  }
  if (currentPanel === 'app-settings') {
    if (appSettingsReturnPanel === 'audio-control') return 'audio';
    if (appSettingsReturnPanel === 'video-export') return 'export';
  }
  return library === 'widgets' ? 'widgets' : 'wallpapers';
}

function updateWorkspaceHeading() {
  const section = activeNavSection();
  const topLevel = currentPanel === 'wallpapers' || currentPanel === 'audio-control' || currentPanel === 'video-export';
  const heading = document.querySelector('.page-heading');
  heading.hidden = !topLevel;
  compactNav.hidden = !topLevel;
  if (topLevel) {
    const titles = {wallpapers: '壁纸库', widgets: '桌面挂件', audio: '音频控制', export: '视频导出'};
    const icons = {wallpapers: '#icon-wall', widgets: '#icon-widget', audio: '#icon-audio', export: '#icon-export'};
    document.querySelector('#page-title').textContent = titles[section] || '壁纸库';
    pageSymbolUse.setAttribute('href', icons[section] || '#icon-wall');
  }
  for (const tab of topTabs) {
    const isSelected = tab.dataset.section === section;
    tab.tabIndex = isSelected ? 0 : -1;
    tab.setAttribute('aria-selected', String(isSelected));
    if (isSelected && tab.dataset.library) libraryPanel.setAttribute('aria-labelledby', tab.id);
  }
  manageWidgetsButton.hidden = library === 'widgets';
  bridge.postMessage({
    type: 'navigation',
    section,
    library: section === 'widgets' ? 'widgets' : 'wallpapers',
    settings: currentPanel === 'app-settings',
  });
}

function cancelResetConfirm() {
  if (resetConfirmTimer) {
    clearTimeout(resetConfirmTimer);
    resetConfirmTimer = 0;
  }
  delete resetButton.dataset.confirm;
  resetButton.textContent = '恢复默认';
}

function focusHeading(el) {
  if (!el) return;
  el.tabIndex = -1;
  el.focus({preventScroll: true});
}

function openSettings(widgetId = '', launcher, returnPanel = 'wallpapers') {
  cancelResetConfirm();
  settingsWidgetId = widgetId;
  settingsReturnPanel = returnPanel;
  settingsLauncher = launcher;
  settingsSearch.value = '';
  renderedSettingsSignature = '';
  renderSettings();
  showPanel('settings');
  focusHeading(settingsTitle);
}

function openAppSettings(launcher) {
  if (currentPanel !== 'app-settings') {
    appSettingsReturnPanel = currentPanel;
    appSettingsLauncher = launcher;
  }
  showPanel('app-settings');
  bridge.postMessage({type: 'getLoginStartup'});
  focusHeading(document.querySelector('#app-settings-title'));
}

function makeCard(item, featured = false, widget = false) {
  const card = element('button', 'card');
  card.type = 'button';
  const current = !widget && item.id === state.selected;
  const activeWidget = widget && widgetCatalog.active.includes(item.id);
  card.classList.toggle('is-current', current && !featured);
  card.dataset[widget ? 'widget' : 'package'] = item.id;
  if (widget) {
    card.setAttribute('aria-label', `${item.name}，${activeWidget ? '已启用' : '未启用'}，进入设置`);
  } else {
    card.setAttribute('aria-label', current ? `${item.name}，使用中，进入设置` : `${item.name}，查看详情`);
  }
  const label = element('span', 'card-name');
  const title = element('strong', '', item.name);
  title.title = item.name;
  label.append(title);
  if (current) {
    label.append(element('small', '', featured ? '设置' : '使用中'));
  } else if (widget) {
    label.append(element('small', activeWidget ? '' : 'is-muted', activeWidget ? '已启用' : '未启用'));
  }
  card.append(coverFor(item, widget), label);
  card.addEventListener('click', () => {
    if (current || widget) {
      openSettings(widget ? item.id : '', card);
    } else {
      inspected = item.id;
      renderDetail();
      showPanel('details');
      focusHeading(detail.querySelector('h1'));
    }
  });
  attachCardContextMenu(card, widget ? 'widget' : 'wallpaper', item);
  return card;
}

function renderGallery() {
  gallery.replaceChildren();
  const widgets = library === 'widgets';
  const label = widgets ? '挂件' : '壁纸';
  const term = search.value.trim().toLocaleLowerCase();
  const items = (widgets ? widgetCatalog.packages : state.packages).filter(item =>
    [item.name, item.id, item.author, item.description].filter(Boolean).join(' ').toLocaleLowerCase().includes(term));
  items.sort((a, b) => (sort.value === 'reverse' ? -1 : 1) * collator.compare(a.name, b.name));
  packageCount.textContent = items.length + ' 个' + label;
  libraryEmpty.hidden = items.length > 0;
  if (!items.length) {
    libraryEmptyTitle.textContent = term ? '没有匹配的' + label : '暂无' + label;
    libraryEmptyDesc.textContent = term ? '清空搜索词重试' : '可在设置中打开本地目录添加';
  }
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
    const selected = tab.dataset.library === library && currentPanel === 'wallpapers';
    tab.tabIndex = selected ? 0 : -1;
    tab.setAttribute('aria-selected', String(selected));
    if (tab.dataset.library === library) libraryPanel.setAttribute('aria-labelledby', tab.id);
  }
  renderGallery();
  updateWorkspaceHeading();
}

function formatDurationClock(seconds) {
  if (!Number.isFinite(seconds) || seconds <= 0) return '';
  const total = Math.round(seconds);
  const h = Math.floor(total / 3600);
  const m = Math.floor((total % 3600) / 60);
  const s = total % 60;
  if (h > 0) return `${h}:${String(m).padStart(2, '0')}:${String(s).padStart(2, '0')}`;
  return `${String(m).padStart(2, '0')}:${String(s).padStart(2, '0')}`;
}

function formatBytesSize(bytes) {
  if (!Number.isFinite(bytes) || bytes <= 0) return '';
  if (bytes >= 1024 * 1024 * 1024) return (bytes / (1024 * 1024 * 1024)).toFixed(2) + ' GB';
  if (bytes >= 1024 * 1024) return (bytes / (1024 * 1024)).toFixed(1) + ' MB';
  if (bytes >= 1024) return (bytes / 1024).toFixed(0) + ' KB';
  return bytes + ' B';
}

function formatElapsedTime(ms) {
  if (!Number.isFinite(ms) || ms < 0) return '';
  const totalSec = ms / 1000;
  if (totalSec < 60) return totalSec.toFixed(1) + ' 秒';
  const m = Math.floor(totalSec / 60);
  const s = Math.round(totalSec % 60);
  return `${m} 分 ${s} 秒`;
}

function parseTimeSeconds(text) {
  const trimmed = String(text || '').trim();
  if (!trimmed) return null;
  if (/^\d+(?:\.\d+)?$/.test(trimmed)) {
    const val = Number(trimmed);
    return Number.isFinite(val) && val >= 0 ? val : Number.NaN;
  }
  const parts = trimmed.split(':');
  if (parts.length < 2 || parts.length > 3) return Number.NaN;
  let total = 0;
  for (let i = 0; i < parts.length; ++i) {
    const seg = parts[i].trim();
    const pattern = i === parts.length - 1 ? /^\d+(?:\.\d+)?$/ : /^\d+$/;
    if (!pattern.test(seg)) return Number.NaN;
    total = total * 60 + Number(seg);
  }
  return Number.isFinite(total) && total >= 0 ? total : Number.NaN;
}

function exportDimensions() {
  if (exportResolution.value !== 'custom') {
    const [w, h] = exportResolution.value.split('x').map(Number);
    return {width: w || 1920, height: h || 1080};
  }
  return {width: Math.round(Number(exportWidth.value)), height: Math.round(Number(exportHeight.value))};
}

function exportTargetFps() {
  if (exportFpsPreset.value !== 'custom') return Number(exportFpsPreset.value) || 60;
  return Number(exportFps.value);
}

function updateExportConditionalFields() {
  exportCustomSizeChildren.hidden = exportResolution.value !== 'custom';
  exportCustomFpsChildren.hidden = exportFpsPreset.value !== 'custom';
  exportTrimChildren.hidden = !exportTrimEnabled.checked;
  exportTrackChildren.hidden = !exportTrackEnabled.checked;
  exportClearCover.hidden = !exportTrackCover.value;
  exportClearLyrics.hidden = !exportTrackLyrics.value;
  updateExportSummary();
}

function setExportInlineMessage(text, tone = 'info') {
  if (!text) {
    exportMessage.hidden = true;
    exportMessage.textContent = '';
    return;
  }
  exportMessage.textContent = text;
  exportMessage.dataset.tone = tone;
  exportMessage.setAttribute('role', tone === 'error' ? 'alert' : 'status');
  exportMessage.hidden = false;
}

function hideOverwriteConfirm() {
  pendingExportPayload = null;
  exportOverwriteConfirm.hidden = true;
  exportOverwriteText.textContent = '';
}

function exportStageText(stage, cancelRequested) {
  if (cancelRequested && stage !== 'cancelled' && stage !== 'completed' && stage !== 'failed') {
    return '正在中断导出…';
  }
  const labels = {
    decoding: '正在解码音频',
    stems: '正在分离声部',
    analyzing: '正在离线分析',
    preparing: '正在准备离屏画布',
    rendering: '正在渲染视频帧',
    muxing: '正在封装 MP4',
    completed: '导出完成',
    cancelled: '已中断导出',
    failed: '导出失败',
  };
  return labels[stage] || stage || '处理中';
}

function updateExportSummary() {
  const current = state.packages.find(item => item.id === state.selected);
  const dims = exportDimensions();
  const fps = exportTargetFps();
  const busy = Boolean(exportJobState.busy);
  const envBlocked = !exportInfoState.ffmpegAvailable || !exportInfoState.wallpaperFrameClock || !current;

  const activeTags = [];
  if (exportTrimEnabled.checked) activeTags.push('裁剪');
  if (exportAudioSource.value !== 'mix') activeTags.push('声部');
  if (exportIncludeWidgets.checked) activeTags.push('挂件');
  if (!exportTrackEnabled.checked) activeTags.push('无题签');
  else if (exportTrackCover.value || exportTrackLyrics.value) activeTags.push('含封面/歌词');
  exportAdvancedMeta.replaceChildren();
  if (activeTags.length) {
    exportAdvancedMeta.append(element('span', 'summary-dot'), element('span', '', activeTags.join(' · ')));
  }

  if (exportAudioPath.value && current) {
    const parts = [`${dims.width || '?'} × ${dims.height || '?'}`, `${fps || '?'} fps`, current.name];
    if (exportIncludeWidgets.checked && widgetCatalog.active.length) {
      parts.push(`叠加 ${widgetCatalog.active.length} 个挂件`);
    }
    exportSummary.textContent = parts.join(' · ');
  } else if (!current) {
    exportSummary.textContent = '请先在壁纸库中选择壁纸';
  } else {
    exportSummary.textContent = '选择本地音频后开始导出';
  }

  exportStart.disabled = busy || envBlocked || !exportAudioPath.value.trim() || !exportOutputPath.value.trim();
}

function renderExportContext() {
  const current = state.packages.find(item => item.id === state.selected);
  exportWallpaperCover.replaceChildren();
  if (current) {
    exportWallpaperCover.append(coverFor(current, false));
    exportWallpaperName.textContent = current.name;
    exportWallpaperId.textContent = current.id;
    exportOpenWallpaperSettings.hidden = false;
  } else {
    exportWallpaperCover.append(createIcon('icon-wall', 'icon cover-fallback-icon'));
    exportWallpaperName.textContent = '未选择壁纸';
    exportWallpaperId.textContent = '请先在壁纸库中应用一张壁纸';
    exportOpenWallpaperSettings.hidden = true;
  }

  const activeWidgetCount = widgetCatalog.active.length;
  exportWidgetHint.textContent = activeWidgetCount
    ? `当前已启用 ${activeWidgetCount} 个桌面挂件，将按桌面相对位置叠加`
    : '当前未启用任何桌面挂件';

  for (const opt of exportAudioSource.options) {
    if (opt.value !== 'mix') opt.disabled = !exportInfoState.stemsAvailable;
  }
  if (!exportInfoState.stemsAvailable && exportAudioSource.value !== 'mix') {
    exportAudioSource.value = 'mix';
  }

  if (!exportInfoState.ffmpegAvailable) {
    setBanner(exportEnvBanner, '未检测到随包或本机 ffmpeg，暂无法导出 MP4（请保留程序目录中的 ffmpeg.exe，或配置 MUSE_FFMPEG_PATH / 加入系统 PATH）。', 'error');
    exportEnvBanner.hidden = false;
  } else if (exportInfoState.wallpaperReady && !exportInfoState.wallpaperFrameClock) {
    setBanner(exportEnvBanner, '当前壁纸未接入宿主帧时钟（Frame Clock），无法用于确定性离线视频导出。', 'warning');
    exportEnvBanner.hidden = false;
  } else {
    exportEnvBanner.hidden = true;
  }

  updateExportConditionalFields();
}

function setExportControlsLocked(locked) {
  const controls = [
    exportPickAudio, exportOutputPath, exportPickOutput,
    exportResolution, exportWidth, exportHeight,
    exportFpsPreset, exportFps,
    exportTrimEnabled, exportTrimStart, exportTrimEnd,
    exportAudioSource, exportIncludeWidgets,
    exportTrackEnabled, exportTrackTitle, exportTrackArtist, exportTrackAlbum,
    exportPickCover, exportClearCover, exportPickLyrics, exportClearLyrics,
  ];
  for (const control of controls) control.disabled = locked;
}

function renderExportStatus(data) {
  exportJobState = {
    hasJob: Boolean(data.hasJob),
    busy: Boolean(data.busy),
    job: data.job || null,
  };
  const job = exportJobState.job;
  const busy = exportJobState.busy;
  setExportControlsLocked(busy);

  const exportTab = document.querySelector('#nav-export');
  if (exportTab) exportTab.textContent = busy ? '视频导出 · 进行中' : '视频导出';

  exportStart.hidden = busy;
  exportCancel.hidden = !busy;
  if (busy) {
    hideOverwriteConfirm();
    const cancelPending = Boolean(job?.cancelRequested);
    exportCancel.disabled = cancelPending;
    exportCancelLabel.textContent = cancelPending ? '正在中断…' : '中断导出';
  } else {
    exportCancel.disabled = false;
    exportCancelLabel.textContent = '中断导出';
  }

  if (!job) {
    exportProgressArea.hidden = true;
    exportOpenFile.hidden = true;
    exportRevealFile.hidden = true;
    lastCompletedOutputPath = '';
    updateExportSummary();
    return;
  }

  const stage = job.stage || '';
  const pct = Math.max(0, Math.min(100, (Number(job.progress) || 0) * 100));
  exportProgressArea.hidden = false;
  exportStageLabel.textContent = exportStageText(stage, Boolean(job.cancelRequested));
  exportProgressFill.style.width = pct.toFixed(1) + '%';
  exportProgressTrack.setAttribute('aria-valuenow', String(Math.round(pct)));
  exportProgressFill.dataset.tone = stage === 'completed' ? 'ok' : stage === 'failed' ? 'error' : stage === 'cancelled' ? 'warning' : 'info';

  const output = job.output || {};
  const pillParts = [];
  if (output.workerCount > 1) pillParts.push(`${output.workerCount} 路并行`);
  if (output.videoEncoder) pillParts.push(output.videoEncoder);
  exportEnginePill.textContent = pillParts.join(' · ');
  exportEnginePill.hidden = !pillParts.length;
  exportEnginePill.dataset.tone = stage === 'completed' ? 'ok' : 'info';

  if (busy) {
    const statParts = [pct.toFixed(1) + '%'];
    if (stage === 'rendering' && job.totalFrames > 0) {
      statParts.push(`${job.currentFrame} / ${job.totalFrames} 帧`);
      if (job.stageElapsedMs > 250 && job.currentFrame > 0) {
        const fps = job.currentFrame / (job.stageElapsedMs / 1000);
        statParts.push(fps.toFixed(1) + ' fps');
      }
    }
    exportStats.textContent = statParts.join(' · ');
    exportResultDetail.hidden = true;
    exportOpenFile.hidden = true;
    exportRevealFile.hidden = true;
    setExportInlineMessage('', 'info');
  } else if (stage === 'completed') {
    exportStats.textContent = '100%';
    lastCompletedOutputPath = output.outputPath || '';
    const detailParts = [];
    if (job.elapsedMs > 0) detailParts.push('耗时 ' + formatElapsedTime(job.elapsedMs));
    if (output.fileSizeBytes > 0) detailParts.push(formatBytesSize(output.fileSizeBytes));
    if (job.composition?.width && job.composition?.height && job.composition?.fps) {
      detailParts.push(`${job.composition.width}×${job.composition.height} ${job.composition.fps}fps`);
    }
    if (lastCompletedOutputPath) detailParts.push(lastCompletedOutputPath);
    exportResultDetail.textContent = detailParts.join(' · ');
    exportResultDetail.hidden = !detailParts.length;
    exportOpenFile.hidden = !lastCompletedOutputPath;
    exportRevealFile.hidden = !lastCompletedOutputPath;
    if (Array.isArray(job.warnings) && job.warnings.length) {
      setExportInlineMessage('导出完成（含提示：' + job.warnings[0] + '）', 'warning');
    } else {
      setExportInlineMessage('', 'info');
    }
  } else if (stage === 'cancelled') {
    exportStats.textContent = pct.toFixed(0) + '%';
    exportResultDetail.hidden = true;
    exportOpenFile.hidden = true;
    exportRevealFile.hidden = true;
    setExportInlineMessage('已中断导出并清理临时文件。', 'warning');
  } else if (stage === 'failed') {
    exportStats.textContent = pct.toFixed(0) + '%';
    exportResultDetail.hidden = true;
    exportOpenFile.hidden = true;
    exportRevealFile.hidden = true;
    setExportInlineMessage('导出失败：' + (job.error || '未知错误'), 'error');
  }

  updateExportSummary();
}

function buildExportRequest(overwrite = false) {
  const audioPath = exportAudioPath.value.trim();
  const outputPath = exportOutputPath.value.trim();
  if (!audioPath) {
    setExportInlineMessage('请先选择本地音频文件。', 'error');
    return null;
  }
  if (!outputPath) {
    setExportInlineMessage('请指定输出 MP4 路径。', 'error');
    return null;
  }
  const {width, height} = exportDimensions();
  if (!Number.isInteger(width) || width < 256 || width > 7680 || width % 2 !== 0) {
    setExportInlineMessage('视频宽度必须是 256–7680 之间的偶数。', 'error');
    return null;
  }
  if (!Number.isInteger(height) || height < 256 || height > 4320 || height % 2 !== 0) {
    setExportInlineMessage('视频高度必须是 256–4320 之间的偶数。', 'error');
    return null;
  }
  const fps = exportTargetFps();
  if (!Number.isFinite(fps) || fps < 1 || fps > 120) {
    setExportInlineMessage('目标帧率必须在 1–120 fps 之间。', 'error');
    return null;
  }

  const payload = {
    type: 'startExport',
    audioPath,
    outputPath,
    overwrite,
    width,
    height,
    fps,
    audioSource: exportAudioSource.value || 'mix',
    includeWidgets: Boolean(exportIncludeWidgets.checked),
  };

  if (exportTrimEnabled.checked) {
    const startSec = parseTimeSeconds(exportTrimStart.value);
    const endSec = parseTimeSeconds(exportTrimEnd.value);
    if (Number.isNaN(startSec)) {
      setExportInlineMessage('起始时间格式无效，请使用秒数或 mm:ss（例如 0:30）。', 'error');
      return null;
    }
    if (Number.isNaN(endSec)) {
      setExportInlineMessage('结束时间格式无效，请使用秒数或 mm:ss（例如 1:30）。', 'error');
      return null;
    }
    if (startSec !== null) payload.startSeconds = startSec;
    if (endSec !== null) {
      if (endSec <= (startSec ?? 0)) {
        setExportInlineMessage('结束时间必须大于起始时间。', 'error');
        return null;
      }
      payload.endSeconds = endSec;
    }
  }

  if (exportTrackEnabled.checked) {
    const track = {};
    const title = exportTrackTitle.value.trim();
    const artist = exportTrackArtist.value.trim();
    const album = exportTrackAlbum.value.trim();
    const cover = exportTrackCover.value.trim();
    const lyricsPath = exportTrackLyrics.value.trim();
    if (title) track.title = title;
    if (artist) track.artist = artist;
    if (album) track.album = album;
    if (cover) track.artwork = cover;
    if (lyricsPath) track.lyricsPath = lyricsPath;
    if (Object.keys(track).length) payload.track = track;
  }

  return payload;
}

function renderDetail() {
  detail.replaceChildren();
  const item = state.packages.find(candidate => candidate.id === inspected);
  if (!item || item.id === state.selected) return;

  const media = element('div', 'detail-media');
  media.append(coverFor(item));

  const info = element('aside', 'detail-info');

  const titleGroup = element('div', 'detail-title-group');
  titleGroup.append(
    element('h1', 'detail-title', item.name),
    element('p', 'detail-id', item.id),
  );

  const meta = element('dl', 'detail-meta');
  const addMetaRow = (label, value, attr, placeholder = false) => {
    const row = element('div', 'detail-meta-row');
    const dt = element('dt', '', label);
    const dd = element('dd', placeholder ? 'is-placeholder' : '', value);
    if (attr) dd.dataset[attr] = 'true';
    row.append(dt, dd);
    meta.append(row);
  };
  addMetaRow('作者', item.author || '未署名', 'detailAuthor', !item.author);
  addMetaRow('版本', item.version || '—', 'detailVersion', !item.version);

  const descBlock = element('div', 'detail-desc-block');
  descBlock.append(element('h2', 'detail-section-label', '描述'));
  const desc = element('p', item.description ? 'detail-description' : 'detail-description is-placeholder',
    item.description || '暂无描述');
  desc.dataset.detailDescription = 'true';
  descBlock.append(desc);

  const actions = element('div', 'detail-actions');
  const apply = element('button', 'action detail-apply', '应用壁纸');
  apply.type = 'button';
  apply.addEventListener('click', () => {
    apply.disabled = true;
    bridge.postMessage({type: 'select', id: item.id});
  });
  actions.append(apply);

  info.append(titleGroup, meta, descBlock, actions);
  detail.append(media, info);
}

function estimateGroupWeight(group, defaultValues) {
  let weight = 1;
  for (const row of group.rows) {
    const conds = row.conditions;
    const visibleByDefault = Object.entries(conds).every(([key, allowed]) =>
      Array.isArray(allowed) ? allowed.includes(defaultValues[key]) : defaultValues[key] === allowed);
    weight += visibleByDefault ? 1 : 0.15;
  }
  return weight;
}

function renderSettingColumns(item) {
  const defaults = Object.fromEntries(item.settings.map(s => [s.key, s.default]));
  const weights = settingGroups.map(group => estimateGroupWeight(group, defaults));
  const midpoint = weights.reduce((sum, w) => sum + w, 0) / 2;
  let split = 1;
  let acc = weights[0] || 0;
  while (split < settingGroups.length - 1 && Math.abs(midpoint - acc - weights[split]) < Math.abs(midpoint - acc)) {
    acc += weights[split];
    split += 1;
  }
  for (const groups of [settingGroups.slice(0, split), settingGroups.slice(split)]) {
    if (!groups.length) continue;
    const column = element('div', 'settings-column');
    column.append(...groups.map(({section}) => section));
    settings.append(column);
  }
}

function setBanner(el, text, fallbackTone = 'info') {
  el.textContent = text;
  const tone = text ? toneForStatus(text) : fallbackTone;
  el.dataset.tone = tone;
  el.setAttribute('role', tone === 'error' ? 'alert' : 'status');
}

function updateSettingNotices() {
  const widget = Boolean(settingsWidgetId);
  const audioText = audioStatus.textContent;
  const audioIsError = toneForStatus(audioText) === 'error';
  audioStatus.hidden = !audioText || (widget && !audioIsError);
  mediaStatus.hidden = widget || !mediaStatus.textContent;
  const full = widget && !widgetCatalog.active.includes(settingsWidgetId) && widgetCatalog.active.length >= widgetCatalog.limit;
  const widgetMsg = widgetCatalog.status || (full ? '最多同时启用四个挂件，请先关闭一个。' : '');
  setBanner(widgetStatus, widgetMsg, 'warning');
  widgetStatus.hidden = !widget || !widgetMsg;
  widgetEditTip.hidden = !widget || !widgetCatalog.active.includes(settingsWidgetId);
}

function updateToggleAllLabel() {
  const collapsible = settingGroups.filter(g => g.section.tagName === 'DETAILS' && !g.section.hidden);
  const anyOpen = collapsible.some(g => g.section.open);
  settingsToggleAll.textContent = anyOpen ? '收起全部' : '展开全部';
  settingsToggleAll.hidden = collapsible.length < 2;
}

function syncRenderedValues(viewed, values) {
  for (const setting of viewed.settings) {
    const entry = renderedControlMap.get(setting.key);
    if (!entry) continue;
    const val = values[setting.key] ?? setting.default;
    if (document.activeElement !== entry.input && document.activeElement !== entry.secondary) {
      if (setting.type === 'boolean') entry.input.checked = Boolean(val);
      else if (setting.type === 'font') {
        if (!Array.from(entry.input.options).some(opt => opt.value === val)) {
          entry.refreshFonts?.();
        }
        entry.input.value = val;
      } else entry.input.value = val;
      if (entry.sync) entry.sync();
    }
  }
  updateVisibility(viewed, values);
}

function renderSettings() {
  const widget = Boolean(settingsWidgetId);
  const viewed = widget ? widgetCatalog.packages.find(item => item.id === settingsWidgetId) :
    state.packages.find(item => item.id === state.selected);
  const values = widget ? viewed?.values : state.values;
  const panelName = widget ? '挂件设置' : '壁纸设置';
  settingsPanel.setAttribute('aria-label', panelName);
  settingsTitle.textContent = viewed?.name ?? panelName;
  settingsTitle.title = viewed?.name ?? '';
  if (viewed) {
    const parts = [viewed.id];
    if (viewed.author) parts.push('作者 ' + viewed.author);
    if (viewed.version) parts.push('v' + viewed.version);
    settingsMeta.textContent = parts.join(' · ');
    settingsMeta.hidden = false;
  } else {
    settingsMeta.hidden = true;
  }
  resetButton.hidden = !viewed?.settings.length;
  const enabled = widgetCatalog.active.includes(settingsWidgetId);
  widgetToggle.hidden = !widget || !viewed;
  widgetToggle.textContent = enabled ? '关闭挂件' : '启用挂件';
  widgetToggle.dataset.enabled = String(enabled);
  widgetToggle.disabled = !enabled && widgetCatalog.active.length >= widgetCatalog.limit;
  updateSettingNotices();

  const schemaSig = viewed ? `${widget ? 'w' : 'p'}:${viewed.id}:${viewed.settings.map(s => s.key).join(',')}` : 'none';
  if (viewed && viewed.settings.length && schemaSig === renderedSettingsSignature && settings.children.length) {
    syncRenderedValues(viewed, values);
    return;
  }

  renderedSettingsSignature = schemaSig;
  renderedControlMap = new Map();
  settings.replaceChildren();
  conditionalRows = [];
  settingGroups = [];
  settingsTools.hidden = !viewed || viewed.settings.length < 6;
  settingsSearchEmpty.hidden = true;

  if (!viewed) {
    settings.append(element('p', 'empty', widget ? '此挂件已不可用。' : '请先在浏览中应用壁纸。'));
    return;
  }
  if (!viewed.settings.length) {
    settings.append(element('p', 'empty', widget ? '此挂件没有可调设置。' : '此壁纸没有可调设置。'));
    return;
  }

  const sections = new Map();
  const tree = window.museSettingsTree.plan(viewed.settings);

  function renderNode(node, groupRecord) {
    const {setting, children} = node;
    const row = element('div', 'setting-node');
    row.dataset.settingKey = setting.key;
    if (node.parent) row.dataset.settingParent = node.parent;
    const {field, input, secondary, sync} = createSetting(setting, viewed, values, widget);
    renderedControlMap.set(setting.key, {field, input, secondary, sync});
    row.append(field);
    let branch;
    if (children.length) {
      row.classList.add('has-children');
      branch = element('div', 'setting-children');
      branch.id = 'setting-children-' + setting.key;
      branch.setAttribute('role', 'group');
      branch.setAttribute('aria-label', setting.label + '的相关参数');
      input.setAttribute('aria-controls', branch.id);
      for (const child of children) branch.append(renderNode(child, groupRecord));
      row.append(branch);
    }
    const rowInfo = {
      row,
      field,
      setting,
      group: groupRecord.group,
      conditions: setting.visibleWhen || {},
      branch,
    };
    conditionalRows.push(rowInfo);
    groupRecord.rows.push(rowInfo);
    return row;
  }

  for (const node of tree.roots) {
    const setting = node.setting;
    const group = typeof setting.group === 'string' ? setting.group : '';
    if (!sections.has(group)) {
      const section = element(group ? 'details' : 'section', 'settings-section');
      let countEl = null;
      let dotEl = null;
      if (group) {
        const collapseKey = `${viewed.id}:${group}`;
        section.open = !collapsedGroups.has(collapseKey);
        const summary = element('summary');
        const titleWrap = element('span', 'summary-title-wrap', group);
        const meta = element('span', 'summary-meta');
        dotEl = element('span', 'summary-dot');
        dotEl.hidden = true;
        countEl = element('span', '', '');
        meta.append(dotEl, countEl);
        summary.append(titleWrap, meta);
        section.append(summary);
        section.addEventListener('toggle', () => {
          if (section.open) collapsedGroups.delete(collapseKey);
          else collapsedGroups.add(collapseKey);
          updateToggleAllLabel();
        });
      }
      const controls = element('div', 'settings-controls');
      const groupRecord = {group, section, controls, countEl, dotEl, rows: []};
      sections.set(group, groupRecord);
      settingGroups.push(groupRecord);
      section.append(controls);
    }
    const groupRecord = sections.get(group);
    groupRecord.controls.append(renderNode(node, groupRecord));
  }

  renderSettingColumns(viewed);
  updateVisibility(viewed, values);
}

function renderWallpaperCatalog() {
  if (library === 'wallpapers') renderGallery();
  const viewed = state.packages.find(item => item.id === state.selected);
  currentWallpaper.hidden = !viewed;
  currentCard.replaceChildren();
  if (viewed) currentCard.append(makeCard(viewed, true));
  renderStatusLine();
  renderDetail();
  if (!settingsWidgetId) renderSettings();
}

function updateVisibility(item, values) {
  const query = settingsSearch.value.trim().toLocaleLowerCase();
  let modifiedTotal = 0;
  let visibleTotal = 0;

  for (const info of conditionalRows) {
    const {row, field, setting, group, conditions} = info;
    const condPass = Object.entries(conditions).every(([key, allowed]) =>
      Array.isArray(allowed) ? allowed.includes(values[key]) : values[key] === allowed);
    const modified = !sameSettingValue(setting, values[setting.key], setting.default);
    field.classList.toggle('is-modified', modified);
    if (modified) modifiedTotal += 1;
    info.condPass = condPass;
    info.matchesQuery = !query || `${setting.label} ${setting.key} ${group}`.toLocaleLowerCase().includes(query);
  }

  const rowMap = new Map(conditionalRows.map(info => [info.setting.key, info]));
  function subtreeMatches(info) {
    if (!info.condPass) return false;
    if (info.matchesQuery) return true;
    if (!info.branch) return false;
    return [...info.branch.children].some(child => {
      const childInfo = rowMap.get(child.dataset.settingKey);
      return childInfo ? subtreeMatches(childInfo) : false;
    });
  }

  for (const info of conditionalRows) {
    const show = info.condPass && (!query || subtreeMatches(info));
    info.row.hidden = !show;
    if (show) visibleTotal += 1;
  }
  for (const {branch} of conditionalRows) {
    if (branch) branch.hidden = [...branch.children].every(row => row.hidden);
  }
  for (const group of settingGroups) {
    const visibleCount = group.rows.filter(r => !r.row.hidden).length;
    const modCount = group.rows.filter(r => !sameSettingValue(r.setting, values[r.setting.key], r.setting.default)).length;
    group.section.hidden = visibleCount === 0;
    if (group.countEl) group.countEl.textContent = `${visibleCount} 项`;
    if (group.dotEl) group.dotEl.hidden = modCount === 0;
    if (query && visibleCount > 0 && group.section.tagName === 'DETAILS') group.section.open = true;
  }

  settingsSearchEmpty.hidden = !query || visibleTotal > 0;
  settingsModifiedBadge.textContent = `已修改 ${modifiedTotal} 项`;
  settingsModifiedBadge.hidden = modifiedTotal === 0;
  const allDefault = item.settings.every(setting => sameSettingValue(setting, values[setting.key], setting.default));
  resetButton.disabled = allDefault;
  if (allDefault) cancelResetConfirm();
  updateToggleAllLabel();
}

function createSetting(setting, item, values, widget) {
  const field = element('div', setting.type === 'boolean' ? 'field is-boolean' : 'field');
  const label = element('label', 'field-label', setting.label);
  const value = values[setting.key] ?? setting.default;
  const controls = element('span', setting.type === 'boolean' ? 'control control-end' : 'control');
  const input = element(setting.type === 'select' || setting.type === 'font' ? 'select' : 'input');
  input.dataset.setting = setting.key;
  input.id = 'setting-' + setting.key;
  label.htmlFor = input.id;

  if (setting.type === 'select') {
    for (const option of setting.options) input.add(new Option(option.label, option.value));
  } else if (setting.type === 'font') {
    populateFontSelect(input, setting, value);
  } else if (setting.type === 'number') {
    input.type = 'range';
    input.min = setting.min;
    input.max = setting.max;
    input.step = setting.step;
  } else if (setting.type === 'boolean') {
    input.type = 'checkbox';
    input.setAttribute('role', 'switch');
  } else {
    input.type = 'color';
  }
  if (setting.type === 'boolean') input.checked = Boolean(value);
  else if (setting.type !== 'font') input.value = value;

  const singleReset = element('button', 'field-reset');
  singleReset.type = 'button';
  singleReset.title = '恢复此项默认值';
  singleReset.setAttribute('aria-label', `恢复${setting.label}为默认值`);
  singleReset.append(createIcon('icon-reset'));

  let secondary = null;
  let sync = null;

  function save(next) {
    values[setting.key] = next;
    updateVisibility(item, values);
    bridge.postMessage({type: widget ? 'widgetSetting' : 'setting', id: item.id, key: setting.key, value: next});
  }

  if (setting.type === 'boolean') {
    controls.append(singleReset, input);
    input.addEventListener('input', () => save(input.checked));
  } else if (setting.type === 'number') {
    const exact = element('input', 'exact-value');
    exact.type = 'number';
    exact.setAttribute('aria-label', setting.label + '数值');
    exact.min = setting.min;
    exact.max = setting.max;
    exact.step = setting.step;
    secondary = exact;
    controls.append(input, exact, singleReset);
    sync = () => {
      exact.value = input.value;
      const progress = 100 * (input.valueAsNumber - setting.min) / (setting.max - setting.min || 1);
      input.style.setProperty('--progress', Math.max(0, Math.min(100, progress)) + '%');
    };
    sync();
    input.addEventListener('input', () => { sync(); save(input.valueAsNumber); });
    exact.addEventListener('change', () => {
      if (Number.isFinite(exact.valueAsNumber)) {
        const clamped = Math.min(setting.max, Math.max(setting.min, exact.valueAsNumber));
        input.value = String(clamped);
        save(input.valueAsNumber);
      }
      sync();
    });
    exact.addEventListener('keydown', event => { if (event.key === 'Enter') exact.blur(); });
  } else if (setting.type === 'color') {
    const hex = element('input', 'hex-input');
    hex.type = 'text';
    hex.maxLength = 7;
    hex.spellcheck = false;
    hex.setAttribute('aria-label', setting.label + '十六进制色值');
    secondary = hex;
    sync = () => { hex.value = input.value.toUpperCase(); };
    sync();
    controls.append(input, hex, singleReset);
    input.addEventListener('input', () => {
      sync();
      save(input.value);
    });
    hex.addEventListener('change', () => {
      const raw = hex.value.trim();
      const normalized = raw.startsWith('#') ? raw : '#' + raw;
      if (/^#[0-9a-fA-F]{6}$/.test(normalized)) {
        input.value = normalized.toLowerCase();
        save(input.value);
      }
      sync();
    });
    hex.addEventListener('keydown', event => { if (event.key === 'Enter') hex.blur(); });
  } else {
    controls.append(input, singleReset);
    input.addEventListener('input', () => save(input.value));
  }

  singleReset.addEventListener('click', () => {
    if (setting.type === 'boolean') input.checked = Boolean(setting.default);
    else input.value = setting.default;
    if (sync) sync();
    save(setting.default);
  });

  const refreshFonts = setting.type === 'font'
    ? () => populateFontSelect(input, setting, values[setting.key] ?? setting.default ?? '')
    : null;

  field.append(label, controls);
  return {field, input, secondary, sync, refreshFonts};
}

function goBackFromCurrentPanel() {
  if (currentPanel === 'app-settings') {
    appSettingsBack.click();
  } else if (currentPanel === 'settings' || currentPanel === 'details') {
    document.querySelector(`#${currentPanel} [data-back]`)?.click();
  }
}

window.addEventListener('keydown', event => {
  if (!contextMenu.hidden) {
    const items = [...contextMenu.querySelectorAll('.context-menu-item:not(:disabled)')];
    const currentIdx = items.indexOf(document.activeElement);
    if (event.key === 'Escape') {
      event.preventDefault();
      closeContextMenu(true);
      return;
    }
    if (event.key === 'ArrowDown' || event.key === 'ArrowUp' || event.key === 'Home' || event.key === 'End') {
      event.preventDefault();
      if (!items.length) return;
      let nextIdx = 0;
      if (event.key === 'Home') nextIdx = 0;
      else if (event.key === 'End') nextIdx = items.length - 1;
      else if (event.key === 'ArrowDown') nextIdx = currentIdx < 0 ? 0 : (currentIdx + 1) % items.length;
      else nextIdx = currentIdx <= 0 ? items.length - 1 : currentIdx - 1;
      items[nextIdx].focus({preventScroll: true});
      return;
    }
  }
  if (event.altKey && event.code === 'KeyT' && !event.repeat) {
    event.preventDefault();
    bridge.postMessage({type: 'theme', light: document.documentElement.dataset.theme !== 'light'});
    return;
  }
  if (event.key === 'Escape' && currentPanel !== 'wallpapers') {
    const active = document.activeElement;
    const typing = active && (active.tagName === 'INPUT' || active.tagName === 'SELECT' || active.tagName === 'TEXTAREA');
    if (typing && active.type === 'search' && active.value) {
      active.value = '';
      active.dispatchEvent(new Event('input'));
      return;
    }
    if (!typing) {
      event.preventDefault();
      goBackFromCurrentPanel();
    }
  }
});

document.addEventListener('pointerdown', event => {
  if (!contextMenu.hidden && !contextMenu.contains(event.target)) closeContextMenu(false);
});
window.addEventListener('blur', () => closeContextMenu(false));
window.addEventListener('resize', () => closeContextMenu(false));
window.addEventListener('scroll', () => closeContextMenu(false), {passive: true});
libraryPanel.addEventListener('contextmenu', event => {
  if (event.target.closest('input, select, textarea, [data-package], [data-widget]')) return;
  event.preventDefault();
  openContextMenu(event.clientX, event.clientY, library === 'widgets' ? '挂件库' : '壁纸库', browseContextEntries(libraryPanel), libraryPanel);
});
document.addEventListener('contextmenu', event => {
  if (event.target.closest('input, textarea')) return;
  event.preventDefault();
});

sort.addEventListener('change', renderGallery);
search.addEventListener('input', renderGallery);
settingsSearch.addEventListener('input', () => {
  const widget = Boolean(settingsWidgetId);
  const viewed = widget ? widgetCatalog.packages.find(item => item.id === settingsWidgetId) :
    state.packages.find(item => item.id === state.selected);
  if (viewed) updateVisibility(viewed, widget ? viewed.values : state.values);
});
settingsToggleAll.addEventListener('click', () => {
  const collapsible = settingGroups.filter(g => g.section.tagName === 'DETAILS' && !g.section.hidden);
  const shouldOpen = !collapsible.some(g => g.section.open);
  for (const g of collapsible) g.section.open = shouldOpen;
  updateToggleAllLabel();
});

audioAlertPill?.addEventListener('click', () => activateSection('audio'));
audioCardLink.addEventListener('click', () => activateSection('audio'));
pauseToggle.addEventListener('click', () => bridge.postMessage({type: 'togglePause'}));
manageWidgetsButton.addEventListener('click', () => {
  selectLibrary('widgets');
  showPanel('wallpapers');
  document.querySelector('#library-widgets')?.focus();
});

themeLightButton.addEventListener('click', () => bridge.postMessage({type: 'theme', light: true}));
themeDarkButton.addEventListener('click', () => bridge.postMessage({type: 'theme', light: false}));
openStartupApps.addEventListener('click', () => bridge.postMessage({type: 'openStartupApps'}));
openDataDir.addEventListener('click', () => bridge.postMessage({type: 'openDataDirectory'}));
reloadPackagesButton.addEventListener('click', () => {
  reloadPackagesButton.disabled = true;
  bridge.postMessage({type: 'reloadPackages'});
  showToast('已重新扫描内容库');
  setTimeout(() => { reloadPackagesButton.disabled = false; }, 1000);
});

appSettingsBack.addEventListener('click', () => {
  const lostDetail = appSettingsReturnPanel === 'details' && (!inspected || inspected === state.selected);
  const panel = lostDetail ? 'wallpapers' : appSettingsReturnPanel;
  showPanel(panel, true);
  const fallback = panel === 'wallpapers' ? libraryTabs.find(tab => tab.dataset.library === library)
    : panel === 'audio-control' ? document.querySelector('#nav-audio')
    : panel === 'video-export' ? document.querySelector('#nav-export')
    : document.querySelector(`#${panel} [data-back]`);
  const target = appSettingsLauncher?.isConnected && appSettingsLauncher.getClientRects().length ? appSettingsLauncher : fallback;
  appSettingsLauncher = undefined;
  target?.focus({preventScroll: true});
});

exportOpenWallpaperSettings.addEventListener('click', event => openSettings('', event.currentTarget, 'video-export'));
exportPickAudio.addEventListener('click', () => {
  hideOverwriteConfirm();
  bridge.postMessage({type: 'pickExportAudio'});
});
exportPickOutput.addEventListener('click', () => {
  hideOverwriteConfirm();
  bridge.postMessage({type: 'pickExportOutput', suggestedPath: exportOutputPath.value.trim()});
});
exportPickCover.addEventListener('click', () => bridge.postMessage({type: 'pickExportCover'}));
exportClearCover.addEventListener('click', () => {
  exportTrackCover.value = '';
  updateExportConditionalFields();
});
exportPickLyrics.addEventListener('click', () => bridge.postMessage({type: 'pickExportLyrics'}));
exportClearLyrics.addEventListener('click', () => {
  exportTrackLyrics.value = '';
  updateExportConditionalFields();
});
for (const control of [exportOutputPath, exportResolution, exportWidth, exportHeight, exportFpsPreset, exportFps,
  exportTrimEnabled, exportTrimStart, exportTrimEnd, exportAudioSource, exportIncludeWidgets,
  exportTrackEnabled, exportTrackTitle, exportTrackArtist, exportTrackAlbum]) {
  const eventName = control.tagName === 'SELECT' || control.type === 'checkbox' ? 'change' : 'input';
  control.addEventListener(eventName, () => {
    if (control === exportOutputPath) {
      hideOverwriteConfirm();
      exportOutputHint.hidden = true;
    }
    updateExportConditionalFields();
  });
}
exportStart.addEventListener('click', () => {
  hideOverwriteConfirm();
  setExportInlineMessage('', 'info');
  const payload = buildExportRequest(false);
  if (!payload) return;
  pendingExportPayload = payload;
  bridge.postMessage(payload);
});
exportOverwriteYes.addEventListener('click', () => {
  const payload = pendingExportPayload ? {...pendingExportPayload, overwrite: true} : buildExportRequest(true);
  hideOverwriteConfirm();
  if (!payload) return;
  setExportInlineMessage('', 'info');
  bridge.postMessage(payload);
});
exportOverwriteChange.addEventListener('click', () => {
  hideOverwriteConfirm();
  bridge.postMessage({type: 'pickExportOutput', suggestedPath: exportOutputPath.value.trim()});
});
exportOverwriteNo.addEventListener('click', () => hideOverwriteConfirm());
exportCancel.addEventListener('click', () => {
  exportCancel.disabled = true;
  bridge.postMessage({type: 'cancelExport'});
});
exportOpenFile.addEventListener('click', () => {
  if (lastCompletedOutputPath) bridge.postMessage({type: 'openExportFile', path: lastCompletedOutputPath});
});
exportRevealFile.addEventListener('click', () => {
  if (lastCompletedOutputPath) bridge.postMessage({type: 'revealExportFile', path: lastCompletedOutputPath});
});

pauseOnFullscreen.addEventListener('change', () => {
  bridge.postMessage({type: 'pauseOnFullscreen', enabled: pauseOnFullscreen.checked});
});
loginStartup.addEventListener('change', () => {
  loginStartup.disabled = true;
  bridge.postMessage({type: 'loginStartup', enabled: loginStartup.checked});
});

function activateSection(section) {
  settingsWidgetId = '';
  settingsReturnPanel = 'wallpapers';
  settingsLauncher = undefined;
  if (section === 'audio') {
    showPanel('audio-control');
  } else if (section === 'export') {
    showPanel('video-export');
  } else {
    selectLibrary(section === 'widgets' ? 'widgets' : 'wallpapers');
    showPanel('wallpapers');
  }
}

for (const [index, tab] of topTabs.entries()) {
  tab.addEventListener('click', () => activateSection(tab.dataset.section));
  tab.addEventListener('keydown', event => {
    const prev = (index - 1 + topTabs.length) % topTabs.length;
    const nextIdx = (index + 1) % topTabs.length;
    const next = {ArrowLeft: prev, ArrowRight: nextIdx, Home: 0, End: topTabs.length - 1}[event.key];
    if (next === undefined) return;
    event.preventDefault();
    activateSection(topTabs[next].dataset.section);
    topTabs[next].focus();
  });
}

widgetToggle.addEventListener('click', () => {
  const enabled = !widgetCatalog.active.includes(settingsWidgetId);
  widgetToggle.disabled = true;
  bridge.postMessage({type: 'widget', id: settingsWidgetId, enabled});
});

resetButton.addEventListener('click', () => {
  if (resetButton.dataset.confirm !== 'true') {
    resetButton.dataset.confirm = 'true';
    resetButton.textContent = '确认恢复？';
    resetConfirmTimer = setTimeout(cancelResetConfirm, 4000);
    return;
  }
  cancelResetConfirm();
  resetButton.disabled = true;
  bridge.postMessage(settingsWidgetId ?
    {type: 'resetWidgetSettings', id: settingsWidgetId} : {type: 'resetSettings', id: state.selected});
});

for (const back of document.querySelectorAll('[data-back]')) {
  back.addEventListener('click', () => {
    cancelResetConfirm();
    const widgetId = settingsWidgetId;
    const targetPanel = currentPanel === 'settings' && !widgetId ? settingsReturnPanel : 'wallpapers';
    const focusId = currentPanel === 'settings' ? state.selected : inspected;
    const launcher = settingsLauncher;
    settingsWidgetId = '';
    settingsReturnPanel = 'wallpapers';
    settingsLauncher = undefined;
    showPanel(targetPanel, true);
    if (targetPanel === 'video-export') {
      const target = launcher?.isConnected ? launcher : exportOpenWallpaperSettings;
      target?.focus({preventScroll: true});
      return;
    }
    const cards = document.querySelectorAll(widgetId ? '[data-widget]' : '[data-package]');
    const fallback = [...cards].find(card => widgetId ? card.dataset.widget === widgetId : card.dataset.package === focusId);
    const visibleLauncher = launcher?.isConnected ? launcher : fallback;
    (visibleLauncher ?? libraryTabs.find(tab => tab.dataset.library === library))?.focus({preventScroll: true});
  });
}

function updateThemeButtons(light) {
  themeLightButton.setAttribute('aria-pressed', String(light));
  themeDarkButton.setAttribute('aria-pressed', String(!light));
}

bridge.addEventListener('message', ({data}) => {
  if (data.type === 'catalog') {
    state = data;
    if (!state.packages.some(item => item.id === inspected)) inspected = '';
    const applied = currentPanel === 'details' && inspected && inspected === state.selected;
    if (currentPanel === 'details' && (!inspected || applied)) showPanel('wallpapers');
    renderWallpaperCatalog();
    renderExportContext();
    if (applied) currentCard.firstElementChild?.focus();
  } else if (data.type === 'widgets') {
    renderWidgets(data);
  } else if (data.type === 'status') {
    baseStatusText = data.text || '';
    renderStatusLine();
  } else if (data.type === 'playback') {
    playbackState = {paused: Boolean(data.paused), reason: data.reason || 'none'};
    renderStatusLine();
  } else if (data.type === 'loginStartup') {
    loginStartup.checked = data.enabled;
    loginStartup.disabled = !data.supported;
    const notice = data.notice || (!data.supported ? '当前平台不支持登录自启。' : '');
    setBanner(loginStartupStatus, notice, 'warning');
    loginStartupNoticeRow.hidden = !notice;
    openStartupApps.hidden = !data.disabledByWindows;
  } else if (data.type === 'pauseOnFullscreen') {
    pauseOnFullscreen.checked = data.enabled;
    pauseOnFullscreen.disabled = false;
  } else if (data.type === 'captureMode') {
    const modeLabels = {
      output: '系统输出',
      microphone: '麦克风',
      mixed: '混合采集',
      file: '本地音频',
      stopped: '已停止',
    };
    lastCaptureError = data.error || '';
    if (audioAlertPill && audioAlertText) {
      audioAlertText.textContent = lastCaptureError ? '音频异常' : '';
      audioAlertPill.title = lastCaptureError;
      audioAlertPill.hidden = !lastCaptureError || currentPanel === 'audio-control';
    }
    audioCardTitle.textContent = modeLabels[data.mode] || '系统输出';
    audioCardSubtitle.textContent = lastCaptureError ? '采集异常，点击处理' : (data.mode === 'stopped' ? '已停止采集' : '音频输入正常');
    audioCardLink.dataset.tone = lastCaptureError ? 'error' : 'ok';
  } else if (data.type === 'audioConsoleState') {
    audioConsole?.handleState(data);
  } else if (data.type === 'audioConsoleActive') {
    audioConsole?.setVisible(Boolean(data.active) && currentPanel === 'audio-control');
  } else if (data.type === 'audioDevices') {
    audioConsole?.handleDevices(data);
  } else if (data.type === 'audioConsoleFrame') {
    audioConsole?.handleFrame(data);
  } else if (data.type === 'audioMedia') {
    audioConsole?.handleMedia(data);
  } else if (data.type === 'hostInfo') {
    if (Array.isArray(data.systemFonts)) {
      hostSystemFonts = data.systemFonts.filter(name => typeof name === 'string' && name.trim());
      for (const entry of renderedControlMap.values()) {
        if (entry.refreshFonts) entry.refreshFonts();
      }
    }
    dataDirPath.textContent = data.dataDirectory || '';
    dataDirPath.hidden = !data.dataDirectory;
    if (data.mcpUrl) {
      mcpInfo.textContent = data.mcpUrl;
      mcpInfo.dataset.tone = 'ok';
    } else if (data.mcpError) {
      mcpInfo.textContent = '不可用';
      mcpInfo.title = data.mcpError;
      mcpInfo.dataset.tone = 'warning';
    } else {
      mcpInfo.textContent = '未运行';
      mcpInfo.dataset.tone = 'info';
    }
  } else if (data.type === 'audioStatus') {
    setBanner(audioStatus, data.text || '', 'info');
    updateSettingNotices();
  } else if (data.type === 'mediaStatus') {
    setBanner(mediaStatus, data.text || '', 'info');
    updateSettingNotices();
  } else if (data.type === 'theme') {
    const light = Boolean(data.light);
    const nextTheme = light ? 'light' : 'dark';
    if (document.documentElement.dataset.theme !== nextTheme) {
      document.documentElement.classList.add('is-theme-switching');
      document.documentElement.dataset.theme = nextTheme;
      void document.documentElement.offsetHeight;
      requestAnimationFrame(() => {
        document.documentElement.classList.remove('is-theme-switching');
        audioConsole?.redraw();
      });
    }
    updateThemeButtons(light);
  } else if (data.type === 'exportInfo') {
    exportInfoState = {
      ffmpegAvailable: Boolean(data.ffmpegAvailable),
      ffmpegError: data.ffmpegError || '',
      stemsAvailable: Boolean(data.stemsAvailable),
      wallpaperReady: Boolean(data.wallpaperReady),
      wallpaperFrameClock: data.wallpaperFrameClock !== false,
    };
    renderExportContext();
  } else if (data.type === 'exportAudioSelected') {
    hideOverwriteConfirm();
    setExportInlineMessage('', 'info');
    exportAudioPath.value = data.audioPath || '';
    exportOutputPath.value = data.defaultOutputPath || '';
    exportAudioDuration = Number(data.durationSeconds) || 0;
    const metaParts = [];
    const durText = formatDurationClock(exportAudioDuration);
    if (durText) metaParts.push('时长 ' + durText);
    const hasTags = Boolean(data.title || data.artist || data.album);
    if (hasTags) metaParts.push('已读取内嵌曲目标签');
    exportAudioMeta.textContent = metaParts.join(' · ');
    exportAudioMeta.hidden = !metaParts.length;
    if (data.outputExists) {
      exportOutputHint.textContent = '同名文件已存在，开始导出时将询问是否覆盖';
      exportOutputHint.hidden = false;
    } else {
      exportOutputHint.hidden = true;
    }
    exportTrackTitle.value = data.title || '';
    exportTrackArtist.value = data.artist || '';
    exportTrackAlbum.value = data.album || '';
    updateExportConditionalFields();
  } else if (data.type === 'exportOutputSelected') {
    hideOverwriteConfirm();
    exportOutputPath.value = data.outputPath || '';
    if (data.outputExists) {
      exportOutputHint.textContent = '该文件已存在，开始导出时将询问是否覆盖';
      exportOutputHint.hidden = false;
    } else {
      exportOutputHint.hidden = true;
    }
    updateExportSummary();
  } else if (data.type === 'exportCoverSelected') {
    exportTrackCover.value = data.path || '';
    updateExportConditionalFields();
  } else if (data.type === 'exportLyricsSelected') {
    exportTrackLyrics.value = data.path || '';
    updateExportConditionalFields();
  } else if (data.type === 'exportOverwriteRequired') {
    const targetPath = data.outputPath || exportOutputPath.value.trim();
    const parts = targetPath.split(/[\\/]/);
    const fileName = parts[parts.length - 1] || targetPath;
    exportOverwriteText.textContent = `输出文件「${fileName}」已存在，是否覆盖？`;
    exportOverwriteConfirm.hidden = false;
    exportOverwriteYes.focus({preventScroll: true});
  } else if (data.type === 'exportError') {
    hideOverwriteConfirm();
    setExportInlineMessage(data.error || '无法启动导出任务', 'error');
    updateExportSummary();
  } else if (data.type === 'exportStatus') {
    renderExportStatus(data);
  } else if (data.type === 'navigate') {
    if (data.panel === 'app-settings') openAppSettings();
    else if (data.panel === 'settings') openSettings(typeof data.widgetId === 'string' ? data.widgetId : '');
    else if (data.panel === 'audio') activateSection('audio');
    else if (data.panel === 'export') activateSection('export');
    else activateSection(data.panel === 'widgets' ? 'widgets' : 'wallpapers');
  }
});

updateThemeButtons(document.documentElement.dataset.theme === 'light');
bridge.postMessage({type: 'ready'});
