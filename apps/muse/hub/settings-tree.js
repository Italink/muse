(() => {
  function plan(settings) {
    const nodes = new Map(settings.map(setting => [setting.key,{setting,children:[],parent:null}]));
    const depths = new Map();
    const dependencies = key => {
      const setting = nodes.get(key)?.setting;
      if (!setting) return [];
      return [...new Set([setting.parent,...Object.keys(setting.visibleWhen || {})])]
        .filter(parent => parent !== key && nodes.has(parent));
    };
    function depth(key, seen = new Set()) {
      if (depths.has(key)) return depths.get(key);
      if (seen.has(key)) return 0;
      const trail = new Set(seen).add(key);
      const result = 1 + Math.max(0,...dependencies(key).map(parent => depth(parent,trail)));
      depths.set(key,result);
      return result;
    }
    for (const [key,node] of nodes) {
      if (nodes.has(node.setting.parent) && node.setting.parent !== key) node.parent = node.setting.parent;
      else {
        const parents = Object.keys(node.setting.visibleWhen || {}).filter(parent => nodes.has(parent) && parent !== key);
        parents.sort((a,b) => depth(a) - depth(b));
        node.parent = parents.at(-1) || null;
      }
    }
    for (const [key,node] of nodes) {
      const seen = new Set([key]);
      let parent = node.parent;
      while (parent && nodes.has(parent)) {
        if (seen.has(parent)) {node.parent = null; break;}
        seen.add(parent); parent = nodes.get(parent).parent;
      }
    }
    const roots = [];
    for (const node of nodes.values()) {
      if (node.parent) nodes.get(node.parent).children.push(node);
      else roots.push(node);
    }
    return {roots,nodes};
  }
  window.museSettingsTree = Object.freeze({plan});
})();
