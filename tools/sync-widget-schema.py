from pathlib import Path
import argparse
import json

parser = argparse.ArgumentParser(description='Generate offline widget defaults from the package manifest.')
parser.add_argument('package', type=Path)
parser.add_argument('--check', action='store_true')
args = parser.parse_args()
schema = json.loads((args.package / 'widget.json').read_text(encoding='utf-8'))['settings']
text = 'window.museWidgetSchema = ' + json.dumps(schema, ensure_ascii=False, separators=(',', ':')) + ';\n'
text += 'window.museWidgetDefaults = Object.freeze(Object.fromEntries(window.museWidgetSchema.map(item => [item.key, item.default])));\n'
target = args.package / 'widget-settings.js'
if args.check:
    if target.read_text(encoding='utf-8') != text:
        raise SystemExit('Widget schema is stale. Run tools/sync-widget-schema.py without --check.')
else:
    target.write_text(text, encoding='utf-8')
