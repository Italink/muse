"""Measure the printed silhouette and chart on actual rendered pixels."""
from pathlib import Path
import json
import math
import sys

import numpy as np
from PIL import Image

root = Path(sys.argv[1])
ev, review = root / 'evidence', root / 'review'
data = json.loads((ev / 'media-frames.json').read_text(encoding='utf-8'))
assert data['ok']
frames = data['sleeve']


def rgb(name):
    with Image.open(review / (name + '.png')) as image:
        return np.asarray(image.convert('RGB'), dtype=float)


def edge(image, a, b, axis, reverse):
    fixed = 1 - axis
    lo, hi = sorted([a[fixed], b[fixed]])
    measured = []
    widths = []
    for i in range(round(lo + (hi-lo)*.16), round(lo + (hi-lo)*.84)):
        predicted = a[axis] + (b[axis]-a[axis])*(i+.5-a[fixed])/(b[fixed]-a[fixed])
        x = round(predicted) + np.arange(-10, 11)
        v = image[i, x] if axis == 0 else image[x, i]
        if reverse:
            x, v = x[::-1], v[::-1]
        low, high = np.median(v[:4]), np.median(v[-4:])
        if high-low < 40:
            continue
        v = (v-low)/(high-low)
        crossings = []
        for cut in (.1, .5, .9):
            candidates = np.nonzero((v[:-1] < cut) & (v[1:] >= cut))[0]
            if not len(candidates):
                break
            j = min(candidates, key=lambda k: abs(x[k]-predicted))
            crossings.append(x[j]+(x[j+1]-x[j])*(cut-v[j])/(v[j+1]-v[j]))
        if len(crossings) == 3:
            measured.append((i, crossings[1]))
            widths.append(abs(crossings[2]-crossings[0]))
    assert len(measured) >= (hi-lo)*.5, 'Insufficient edge contrast'
    indices, points = np.array(measured).T
    coefs = np.polyfit(indices, points, 1)
    differences = points-np.polyval(coefs, indices)
    return dict(rmsPx=float(np.sqrt(np.mean(differences**2))), spreadPx=float(np.median(widths)),
                slopeDeg=math.degrees(math.atan(coefs[0])), centerPx=float(np.polyval(coefs, (lo+hi)*.5)),
                count=len(measured))


def measure(name, frame):
    plane = rgb(name).mean(axis=2)
    tl, tr, br, bl = np.asarray(frame['quad'])
    p, q = np.asarray(frame['bars'])
    bars = [plane[round(y), round(x)] for x,y in (p*(1-t)+q*t for t in np.linspace(0,.995,400))]
    bright, dark = np.percentile(bars, [90, 10])
    edges = dict(left=edge(plane,tl,bl,0,False),right=edge(plane,tr,br,0,True),base=edge(plane,bl,br,1,True))
    return dict(edges=edges, contrast=float((bright-dark)/(bright+dark)),
                baseOnPlate=(edges['base']['centerPx']+frame['origin'][1])*576/frame['size'][1])


report = {n:measure(n, frame) for n,frame in frames.items() if n.endswith('-card') and '-rain' not in n}
new = report['after-4k-card']
for name, result in report.items():
    if not name.startswith('after-'):
        continue
    assert 364 <= result['baseOnPlate'] <= 370, 'Sleeve is not seated on the photographed sill'
    assert abs(result['edges']['base']['slopeDeg']) < .4
    assert result['contrast'] > .69
    assert all(result['edges'][side]['rmsPx'] < .35 for side in ('left','right'))
old = report.get('before-4k-card')
if old:
    if 'typography' in data:
        assert new == old, 'Window lettering must not alter the projected print'
    else:
        for side in ('left','right'):
            assert new['edges'][side]['rmsPx'] < old['edges'][side]['rmsPx']*.7
            assert new['edges'][side]['spreadPx'] < old['edges'][side]['spreadPx']
        assert new['contrast'] >= old['contrast']*.94, 'Sharper outlines must not come from an overall blur'

tl, tr, br, bl = np.array(frames['after-4k-rain-refracted']['quad'])
lo = np.floor((tl+br)*.5-(br-tl)*.29).astype(int)
hi = np.ceil((tl+br)*.5+(br-tl)*.29).astype(int)
delta = np.abs(rgb('after-4k-rain-refracted')-rgb('after-4k-rain-straight'))
refracted = int((delta[lo[1]:hi[1],lo[0]:hi[0]].max(axis=2)>15).sum())
assert refracted > 20, 'The print must remain behind the refracting droplets'
result = dict(ok=True, measured=report, refractedChartPixels=refracted,
              untouchedLettering=frames.get('before-no-cover') == frames['after-no-cover'] if old else None)
(ev/'sleeve-optics.json').write_text(json.dumps(result,indent=2),encoding='utf-8')
print(json.dumps({'ok':True,'4k':new,'refractedChartPixels':refracted}))
