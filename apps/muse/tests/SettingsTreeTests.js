const fs = require('fs');
const vm = require('vm');
const assert = require('assert');
const path = require('path');
const root = path.resolve(__dirname,'../../..');
const scope = {window:{}};
vm.runInNewContext(fs.readFileSync(path.join(root,'apps/muse/hub/settings-tree.js'),'utf8'),scope);
const plan = scope.window.museSettingsTree.plan;
function verify(settings) {
  const before = JSON.stringify(settings), tree = plan(settings), seen = new Set();
  function visit(node,ancestors) {
    assert(!seen.has(node.setting.key)); seen.add(node.setting.key);
    assert(!ancestors.has(node.setting.key));
    const next = new Set(ancestors).add(node.setting.key);
    node.children.forEach(child => {assert.equal(child.parent,node.setting.key); visit(child,next);});
  }
  tree.roots.forEach(node => visit(node,new Set()));
  assert.equal(seen.size,settings.length);
  assert.equal(JSON.stringify(settings),before);
  return tree;
}
const fixture = [{key:'enabled',type:'boolean',group:'one'},
  {key:'mode',type:'select',group:'two',visibleWhen:{enabled:true}},
  {key:'size',type:'number',group:'three',visibleWhen:{enabled:true,mode:'bars'}}];
const tree = verify(fixture);
assert.equal(tree.nodes.get('size').parent,'mode');
assert.equal(tree.nodes.get('mode').parent,'enabled');
verify([{key:'a',visibleWhen:{b:true}},{key:'b',visibleWhen:{a:true}}]);
const packagePaths = [];
for (const [dir, file] of [['wallpapers', 'wallpaper.json'], ['widgets', 'widget.json']]) {
  const base = path.join(root, dir);
  for (const entry of fs.readdirSync(base, {withFileTypes: true})) {
    if (!entry.isDirectory()) continue;
    const candidate = path.join(dir, entry.name, file);
    if (fs.existsSync(path.join(root, candidate))) packagePaths.push(candidate);
  }
}
assert(packagePaths.length >= 3, 'expected built-in wallpaper and widget manifests');
for (const packagePath of packagePaths) {
  const schema = JSON.parse(fs.readFileSync(path.join(root,packagePath),'utf8')).settings;
  const tree = verify(schema);
  for (const setting of schema) {
    for (const dependency of Object.keys(setting.visibleWhen || {})) {
      let current = tree.nodes.get(setting.key).parent, found = false;
      while (current) {if(current===dependency)found=true;current=tree.nodes.get(current).parent;}
      assert(found,`${setting.key} has remote dependency ${dependency}`);
    }
  }
}
let seed = 431;
for (let run=0;run<500;run++) {
  const schema = Array.from({length:64},(_,i)=>({key:'key'+i,visibleWhen:{}}));
  for (const item of schema) {
    for (let j=0;j<4;j++) {
      seed = (Math.imul(seed,1664525)+1013904223)>>>0;
      item.visibleWhen['key'+(seed%64)] = true;
    }
  }
  verify(schema);
}
console.log('PASS dependency ownership, built-in manifests, value preservation and 500 seeded graph cases');
