import {spawn} from 'node:child_process';
import {fileURLToPath} from 'node:url';
for (const name of ['verify-stability.mjs','verify-stems.mjs','verify-flow.mjs','verify-rhythm.mjs','verify-bindings.mjs','verify-motion.mjs','verify-native.mjs']) {
  const code=await new Promise((resolve,reject)=>{const child=spawn(process.execPath,[fileURLToPath(new URL(name,import.meta.url))],{stdio:'inherit',windowsHide:true});child.on('error',reject);child.on('exit',resolve);});
  if(code!==0)process.exit(code??1);
}
console.log('All stem visualizer checks passed');
