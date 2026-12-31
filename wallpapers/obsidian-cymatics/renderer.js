(() => {
  const HERO_PROTO_COUNT = 6;
  const FINE_PROTO_COUNT = 6;
  const MAX_HERO_PER_PROTO = 3200;
  const MAX_FINE_PER_PROTO = 27500;
  const SHADOW_SIZE = 3072;
  const STATE_W = 512;
  const STATE_H = 360;
  const PHYSICS_STEP = 1 / 120;

  function mulberry32(seed) {
    let a = seed >>> 0;
    return () => {
      a = (a + 0x6D2B79F5) >>> 0;
      let t = Math.imul(a ^ (a >>> 15), 1 | a);
      t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
      return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
  }

  function createBaseIcosahedron(subdivide) {
    const t = (1 + Math.sqrt(5)) / 2;
    const rawVerts = [
      [-1,  t,  0], [ 1,  t,  0], [-1, -t,  0], [ 1, -t,  0],
      [ 0, -1,  t], [ 0,  1,  t], [ 0, -1, -t], [ 0,  1, -t],
      [ t,  0, -1], [ t,  0,  1], [-t,  0, -1], [-t,  0,  1]
    ].map(([x, y, z]) => {
      const l = Math.hypot(x, y, z);
      return [x / l, y / l, z / l];
    });

    let faces = [
      [0, 11, 5], [0, 5, 1], [0, 1, 7], [0, 7, 10], [0, 10, 11],
      [1, 5, 9], [5, 11, 4], [11, 10, 2], [10, 7, 6], [7, 1, 8],
      [3, 9, 4], [3, 4, 2], [3, 2, 6], [3, 6, 8], [3, 8, 9],
      [4, 9, 5], [2, 4, 11], [6, 2, 10], [8, 6, 7], [9, 8, 1]
    ];

    const verts = rawVerts.map(v => [...v]);
    if (!subdivide) return {verts, faces};

    const midCache = new Map();
    function getMid(a, b) {
      const key = a < b ? `${a}_${b}` : `${b}_${a}`;
      if (midCache.has(key)) return midCache.get(key);
      const va = verts[a];
      const vb = verts[b];
      let mx = (va[0] + vb[0]) * 0.5;
      let my = (va[1] + vb[1]) * 0.5;
      let mz = (va[2] + vb[2]) * 0.5;
      const len = Math.hypot(mx, my, mz) || 1;
      const idx = verts.length;
      verts.push([mx / len, my / len, mz / len]);
      midCache.set(key, idx);
      return idx;
    }

    const nextFaces = [];
    for (const [i0, i1, i2] of faces) {
      const a = getMid(i0, i1);
      const b = getMid(i1, i2);
      const c = getMid(i2, i0);
      nextFaces.push([i0, a, c], [i1, b, a], [i2, c, b], [a, b, c]);
    }
    return {verts, faces: nextFaces};
  }

  function createChiseledRockMesh(protoIndex, subdivide) {
    const rng = mulberry32(410921 + protoIndex * 7919);
    const {verts, faces} = createBaseIcosahedron(subdivide);

    const archetypes = [
      {scale: [1.18, 0.92, 0.78], cuts: 6, cutMin: 0.56, cutSpan: 0.24, cutHard: 0.96, taper: 0.08, ridge: 0.09, flatW: 0.80},
      {scale: [1.46, 0.96, 0.44], cuts: 5, cutMin: 0.50, cutSpan: 0.26, cutHard: 0.97, taper: -0.10, ridge: 0.06, flatW: 0.84},
      {scale: [0.84, 1.38, 0.68], cuts: 7, cutMin: 0.52, cutSpan: 0.26, cutHard: 0.95, taper: 0.24, ridge: 0.11, flatW: 0.78},
      {scale: [1.06, 1.02, 0.86], cuts: 8, cutMin: 0.62, cutSpan: 0.22, cutHard: 0.86, taper: 0.04, ridge: 0.07, flatW: 0.62},
      {scale: [1.48, 0.64, 0.62], cuts: 7, cutMin: 0.50, cutSpan: 0.28, cutHard: 0.96, taper: 0.18, ridge: 0.14, flatW: 0.86},
      {scale: [0.92, 1.12, 0.96], cuts: 9, cutMin: 0.54, cutSpan: 0.24, cutHard: 0.95, taper: -0.16, ridge: 0.12, flatW: 0.82},
      {scale: [1.12, 1.06, 0.82], cuts: 6, cutMin: 0.54, cutSpan: 0.24, cutHard: 0.96, taper: 0.06, ridge: 0.08, flatW: 0.84},
      {scale: [0.88, 1.26, 0.64], cuts: 5, cutMin: 0.50, cutSpan: 0.26, cutHard: 0.96, taper: 0.26, ridge: 0.10, flatW: 0.85},
      {scale: [1.42, 0.94, 0.40], cuts: 5, cutMin: 0.48, cutSpan: 0.24, cutHard: 0.97, taper: -0.08, ridge: 0.06, flatW: 0.88},
      {scale: [1.24, 0.76, 0.74], cuts: 6, cutMin: 0.52, cutSpan: 0.28, cutHard: 0.94, taper: 0.14, ridge: 0.12, flatW: 0.82},
      {scale: [1.02, 0.96, 0.92], cuts: 7, cutMin: 0.60, cutSpan: 0.24, cutHard: 0.88, taper: 0.02, ridge: 0.07, flatW: 0.68},
      {scale: [1.38, 0.58, 0.56], cuts: 6, cutMin: 0.48, cutSpan: 0.28, cutHard: 0.97, taper: 0.20, ridge: 0.11, flatW: 0.88}
    ];
    const arch = archetypes[protoIndex % archetypes.length];
    const [sx, sy, sz] = arch.scale;

    const planes = [];
    for (let p = 0; p < arch.cuts; p++) {
      let nx = rng() * 2 - 1;
      let ny = rng() * 2 - 1;
      let nz = rng() * 2 - 1;
      const l = Math.hypot(nx, ny, nz) || 1;
      nx /= l; ny /= l; nz /= l;
      const dist = arch.cutMin + rng() * arch.cutSpan;
      planes.push([nx, ny, nz, dist]);
    }

    const shaped = verts.map(([x, y, z]) => {
      let vx = x;
      let vy = y;
      let vz = z;

      for (const [nx, ny, nz, d] of planes) {
        const proj = vx * nx + vy * ny + vz * nz;
        if (proj > d) {
          const bevel = (proj - d) * arch.cutHard;
          vx -= nx * bevel;
          vy -= ny * bevel;
          vz -= nz * bevel;
        }
      }

      const taperScale = 1.0 + vz * arch.taper;
      const bump = 1.0 + Math.sin(vx * 5.1 + protoIndex * 1.7) * Math.cos(vy * 4.7 - protoIndex * 1.3) * arch.ridge;
      return [vx * sx * taperScale * bump, vy * sy * taperScale * bump, vz * sz * bump];
    });

    let cx = 0, cy = 0, cz = 0;
    for (const v of shaped) { cx += v[0]; cy += v[1]; cz += v[2]; }
    cx /= shaped.length; cy /= shaped.length; cz /= shaped.length;

    let maxR = 0.001;
    for (const v of shaped) {
      v[0] -= cx; v[1] -= cy; v[2] -= cz;
      maxR = Math.max(maxR, Math.hypot(v[0], v[1], v[2]));
    }
    for (const v of shaped) {
      v[0] /= maxR; v[1] /= maxR; v[2] /= maxR;
    }

    const smoothNorms = shaped.map(() => [0, 0, 0]);
    const faceNorms = [];
    for (let f = 0; f < faces.length; f++) {
      const [i0, i1, i2] = faces[f];
      const a = shaped[i0], b = shaped[i1], c = shaped[i2];
      const e1x = b[0] - a[0], e1y = b[1] - a[1], e1z = b[2] - a[2];
      const e2x = c[0] - a[0], e2y = c[1] - a[1], e2z = c[2] - a[2];
      const nx = e1y * e2z - e1z * e2y;
      const ny = e1z * e2x - e1x * e2z;
      const nz = e1x * e2y - e1y * e2x;
      const len = Math.hypot(nx, ny, nz) || 1;
      faceNorms.push([nx / len, ny / len, nz / len]);
      for (const idx of [i0, i1, i2]) {
        smoothNorms[idx][0] += nx;
        smoothNorms[idx][1] += ny;
        smoothNorms[idx][2] += nz;
      }
    }
    for (const n of smoothNorms) {
      const len = Math.hypot(n[0], n[1], n[2]) || 1;
      n[0] /= len; n[1] /= len; n[2] /= len;
    }

    const pos = new Float32Array(faces.length * 9);
    const norm = new Float32Array(faces.length * 9);
    const flatW = arch.flatW;
    const smoothW = 1 - flatW;
    for (let f = 0; f < faces.length; f++) {
      const [i0, i1, i2] = faces[f];
      const fn = faceNorms[f];
      const idxs = [i0, i1, i2];
      const base = f * 9;
      for (let k = 0; k < 3; k++) {
        const v = shaped[idxs[k]];
        const sn = smoothNorms[idxs[k]];
        const nx = fn[0] * flatW + sn[0] * smoothW;
        const ny = fn[1] * flatW + sn[1] * smoothW;
        const nz = fn[2] * flatW + sn[2] * smoothW;
        const len = Math.hypot(nx, ny, nz) || 1;
        pos[base + k * 3] = v[0];
        pos[base + k * 3 + 1] = v[1];
        pos[base + k * 3 + 2] = v[2];
        norm[base + k * 3] = nx / len;
        norm[base + k * 3 + 1] = ny / len;
        norm[base + k * 3 + 2] = nz / len;
      }
    }
    return {pos, norm, vertexCount: faces.length * 3};
  }

  function buildFlatPolyMesh(verts, tris, preserveWinding = false) {
    let cx = 0, cy = 0, cz = 0;
    for (const v of verts) { cx += v[0]; cy += v[1]; cz += v[2]; }
    cx /= verts.length; cy /= verts.length; cz /= verts.length;

    let maxR = 0.001;
    const centered = verts.map(v => {
      const dx = v[0] - cx;
      const dy = v[1] - cy;
      const dz = v[2] - cz;
      maxR = Math.max(maxR, Math.hypot(dx, dy, dz));
      return [dx, dy, dz];
    });
    for (const v of centered) {
      v[0] /= maxR; v[1] /= maxR; v[2] /= maxR;
    }

    const pos = new Float32Array(tris.length * 9);
    const norm = new Float32Array(tris.length * 9);
    for (let f = 0; f < tris.length; f++) {
      let [i0, i1, i2] = tris[f];
      const a = centered[i0], b = centered[i1], c = centered[i2];
      let nx = (b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1]);
      let ny = (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]);
      let nz = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
      if (!preserveWinding) {
        const mx = (a[0] + b[0] + c[0]) / 3;
        const my = (a[1] + b[1] + c[1]) / 3;
        const mz = (a[2] + b[2] + c[2]) / 3;
        if (nx * mx + ny * my + nz * mz < 0) {
          const tmp = i1; i1 = i2; i2 = tmp;
          nx = -nx; ny = -ny; nz = -nz;
        }
      }
      const len = Math.hypot(nx, ny, nz) || 1;
      nx /= len; ny /= len; nz /= len;
      const v0 = centered[i0], v1 = centered[i1], v2 = centered[i2];
      const base = f * 9;
      const triVerts = [v0, v1, v2];
      for (let k = 0; k < 3; k++) {
        pos[base + k * 3] = triVerts[k][0];
        pos[base + k * 3 + 1] = triVerts[k][1];
        pos[base + k * 3 + 2] = triVerts[k][2];
        norm[base + k * 3] = nx;
        norm[base + k * 3 + 1] = ny;
        norm[base + k * 3 + 2] = nz;
      }
    }
    return {pos, norm, vertexCount: tris.length * 3};
  }

  function createSimpleBoxMesh(hx, hy, hz) {
    const verts = [
      [-hx, -hy, -hz], [ hx, -hy, -hz], [ hx,  hy, -hz], [-hx,  hy, -hz],
      [-hx, -hy,  hz], [ hx, -hy,  hz], [ hx,  hy,  hz], [-hx,  hy,  hz]
    ];
    const tris = [
      [0, 2, 1], [0, 3, 2],
      [4, 5, 6], [4, 6, 7],
      [0, 1, 5], [0, 5, 4],
      [2, 3, 7], [2, 7, 6],
      [0, 4, 7], [0, 7, 3],
      [1, 2, 6], [1, 6, 5]
    ];
    return buildFlatPolyMesh(verts, tris, false);
  }

  function createBeveledCubeMesh(hx, hy, hz, bevelFrac) {
    const b = Math.min(hx, hy, hz) * bevelFrac;
    const verts = [];
    const idx = new Map();
    const key = (axis, ox, oy, oz) => `${axis}_${ox}_${oy}_${oz}`;
    for (const ox of [-1, 1]) {
      for (const oy of [-1, 1]) {
        for (const oz of [-1, 1]) {
          idx.set(key('x', ox, oy, oz), verts.length);
          verts.push([ox * hx, oy * (hy - b), oz * (hz - b)]);
          idx.set(key('y', ox, oy, oz), verts.length);
          verts.push([ox * (hx - b), oy * hy, oz * (hz - b)]);
          idx.set(key('z', ox, oy, oz), verts.length);
          verts.push([ox * (hx - b), oy * (hy - b), oz * hz]);
        }
      }
    }
    const tris = [];
    const pushQuad = (a, b1, c, d) => { tris.push([a, b1, c], [a, c, d]); };
    for (const s of [-1, 1]) {
      pushQuad(idx.get(key('x', s, -1, -1)), idx.get(key('x', s, 1, -1)), idx.get(key('x', s, 1, 1)), idx.get(key('x', s, -1, 1)));
      pushQuad(idx.get(key('y', -1, s, -1)), idx.get(key('y', 1, s, -1)), idx.get(key('y', 1, s, 1)), idx.get(key('y', -1, s, 1)));
      pushQuad(idx.get(key('z', -1, -1, s)), idx.get(key('z', 1, -1, s)), idx.get(key('z', 1, 1, s)), idx.get(key('z', -1, 1, s)));
    }
    for (const oy of [-1, 1]) {
      for (const oz of [-1, 1]) {
        pushQuad(idx.get(key('y', -1, oy, oz)), idx.get(key('y', 1, oy, oz)), idx.get(key('z', 1, oy, oz)), idx.get(key('z', -1, oy, oz)));
      }
    }
    for (const ox of [-1, 1]) {
      for (const oz of [-1, 1]) {
        pushQuad(idx.get(key('x', ox, -1, oz)), idx.get(key('x', ox, 1, oz)), idx.get(key('z', ox, 1, oz)), idx.get(key('z', ox, -1, oz)));
      }
    }
    for (const ox of [-1, 1]) {
      for (const oy of [-1, 1]) {
        pushQuad(idx.get(key('x', ox, oy, -1)), idx.get(key('x', ox, oy, 1)), idx.get(key('y', ox, oy, 1)), idx.get(key('y', ox, oy, -1)));
      }
    }
    for (const ox of [-1, 1]) {
      for (const oy of [-1, 1]) {
        for (const oz of [-1, 1]) {
          tris.push([idx.get(key('x', ox, oy, oz)), idx.get(key('y', ox, oy, oz)), idx.get(key('z', ox, oy, oz))]);
        }
      }
    }
    return buildFlatPolyMesh(verts, tris, false);
  }

  function createCrystalPrismMesh(sides, bodyH, tipH) {
    const verts = [[0, 0, bodyH + tipH], [0, 0, -(bodyH + tipH)]];
    for (let i = 0; i < sides; i++) {
      const a = (i / sides) * Math.PI * 2;
      const ca = Math.cos(a), sa = Math.sin(a);
      verts.push([ca, sa, bodyH]);
      verts.push([ca, sa, -bodyH]);
    }
    const tris = [];
    for (let i = 0; i < sides; i++) {
      const n = (i + 1) % sides;
      const t0 = 2 + i * 2;
      const b0 = 3 + i * 2;
      const t1 = 2 + n * 2;
      const b1 = 3 + n * 2;
      tris.push([0, t0, t1]);
      tris.push([1, b1, b0]);
      if (bodyH > 0.01) {
        tris.push([t0, b0, b1], [t0, b1, t1]);
      }
    }
    return buildFlatPolyMesh(verts, tris, true);
  }

  function createTruncatedOctahedronMesh(trunc) {
    if (trunc <= 0.01) {
      return createCrystalPrismMesh(4, 0, 1.08);
    }
    const t = trunc;
    const u = 1 - t;
    const verts = [
      [u, t, 0], [u, -t, 0], [u, 0, t], [u, 0, -t],
      [-u, t, 0], [-u, -t, 0], [-u, 0, t], [-u, 0, -t],
      [t, u, 0], [-t, u, 0], [0, u, t], [0, u, -t],
      [t, -u, 0], [-t, -u, 0], [0, -u, t], [0, -u, -t],
      [t, 0, u], [-t, 0, u], [0, t, u], [0, -t, u],
      [t, 0, -u], [-t, 0, -u], [0, t, -u], [0, -t, -u]
    ];
    const tris = [
      [0, 2, 1], [1, 2, 3], [4, 5, 6], [5, 7, 6],
      [8, 10, 9], [9, 10, 11], [12, 13, 14], [13, 15, 14],
      [16, 18, 17], [17, 18, 19], [20, 21, 22], [21, 23, 22]
    ];
    const hexFaces = [
      [0, 8, 10, 18, 16, 2],
      [4, 6, 17, 18, 10, 9],
      [0, 3, 20, 22, 11, 8],
      [4, 9, 11, 22, 21, 7],
      [1, 2, 16, 19, 14, 12],
      [5, 13, 14, 19, 17, 6],
      [1, 12, 15, 23, 20, 3],
      [5, 7, 21, 23, 15, 13]
    ];
    for (const f of hexFaces) {
      for (let i = 1; i < f.length - 1; i++) {
        tris.push([f[0], f[i], f[i + 1]]);
      }
    }
    return buildFlatPolyMesh(verts, tris, false);
  }

  function createStarPolyhedronMesh(points, innerR, thickness) {
    const verts = [[0, 0, thickness], [0, 0, -thickness]];
    const ringCount = points * 2;
    for (let i = 0; i < ringCount; i++) {
      const a = (i / ringCount) * Math.PI * 2;
      const r = i % 2 === 0 ? 1.0 : innerR;
      verts.push([Math.cos(a) * r, Math.sin(a) * r, 0]);
    }
    const tris = [];
    for (let i = 0; i < ringCount; i++) {
      const c0 = 2 + i;
      const c1 = 2 + ((i + 1) % ringCount);
      tris.push([0, c0, c1]);
      tris.push([1, c1, c0]);
    }
    return buildFlatPolyMesh(verts, tris, true);
  }

  function createBrilliantGemMesh(sides, tableR, crownH, pavH) {
    const verts = [[0, 0, crownH], [0, 0, -pavH]];
    for (let i = 0; i < sides; i++) {
      const a = (i / sides) * Math.PI * 2;
      verts.push([Math.cos(a) * tableR, Math.sin(a) * tableR, crownH]);
      verts.push([Math.cos(a), Math.sin(a), 0]);
    }
    const tris = [];
    for (let i = 0; i < sides; i++) {
      const n = (i + 1) % sides;
      const t0 = 2 + i * 2;
      const g0 = 3 + i * 2;
      const t1 = 2 + n * 2;
      const g1 = 3 + n * 2;
      tris.push([0, t0, t1]);
      tris.push([t0, g0, g1], [t0, g1, t1]);
      tris.push([1, g1, g0]);
    }
    return buildFlatPolyMesh(verts, tris, true);
  }

  function createShapeMeshes(shapeName) {
    if (shapeName === 'stone') {
      const hero = [];
      const fine = [];
      for (let i = 0; i < HERO_PROTO_COUNT; i++) hero.push(createChiseledRockMesh(i, true));
      for (let i = 0; i < FINE_PROTO_COUNT; i++) fine.push(createChiseledRockMesh(i + HERO_PROTO_COUNT, false));
      return {hero, fine};
    }
    if (shapeName === 'cube') {
      return {
        hero: [
          createBeveledCubeMesh(1.0, 1.0, 1.0, 0.14),
          createBeveledCubeMesh(1.25, 1.0, 0.72, 0.13),
          createBeveledCubeMesh(0.78, 0.78, 1.45, 0.14),
          createBeveledCubeMesh(1.38, 1.18, 0.46, 0.14),
          createBeveledCubeMesh(1.05, 0.92, 0.98, 0.22),
          createBeveledCubeMesh(0.90, 1.32, 0.84, 0.12)
        ],
        fine: [
          createSimpleBoxMesh(1.0, 1.0, 1.0),
          createSimpleBoxMesh(1.22, 0.96, 0.65),
          createSimpleBoxMesh(0.80, 0.80, 1.30),
          createSimpleBoxMesh(1.30, 1.15, 0.45),
          createSimpleBoxMesh(1.04, 0.96, 1.00),
          createSimpleBoxMesh(0.88, 1.18, 0.78)
        ]
      };
    }
    if (shapeName === 'star') {
      return {
        hero: [
          createStarPolyhedronMesh(4, 0.36, 0.42),
          createStarPolyhedronMesh(5, 0.42, 0.36),
          createStarPolyhedronMesh(6, 0.44, 0.38),
          createStarPolyhedronMesh(8, 0.48, 0.34),
          createStarPolyhedronMesh(4, 0.28, 0.50),
          createBrilliantGemMesh(6, 0.46, 0.34, 0.82)
        ],
        fine: [
          createStarPolyhedronMesh(4, 0.38, 0.44),
          createStarPolyhedronMesh(5, 0.44, 0.38),
          createCrystalPrismMesh(4, 0.0, 1.12),
          createCrystalPrismMesh(6, 0.0, 0.96),
          createStarPolyhedronMesh(4, 0.32, 0.48),
          createCrystalPrismMesh(5, 0.0, 1.02)
        ]
      };
    }
    return {
      hero: [
        createBeveledCubeMesh(1.0, 1.0, 1.0, 0.15),
        createCrystalPrismMesh(6, 0.64, 0.56),
        createStarPolyhedronMesh(4, 0.36, 0.42),
        createTruncatedOctahedronMesh(0.20),
        createStarPolyhedronMesh(6, 0.44, 0.36),
        createBrilliantGemMesh(8, 0.50, 0.32, 0.78)
      ],
      fine: [
        createSimpleBoxMesh(1.0, 1.0, 0.92),
        createCrystalPrismMesh(4, 0.0, 1.10),
        createStarPolyhedronMesh(4, 0.40, 0.44),
        createCrystalPrismMesh(6, 0.0, 1.02),
        createSimpleBoxMesh(1.24, 1.12, 0.42),
        createCrystalPrismMesh(5, 0.0, 1.02)
      ]
    };
  }

  function generateRockInstances(count, seed, minSize, maxSize, power) {
    const polarSize = new Float32Array(count * 4);
    const axisOrbit = new Float32Array(count * 4);
    const colorSeed = new Float32Array(count * 4);
    const rng = mulberry32(seed);

    for (let i = 0; i < count; i++) {
      const o = i * 4;
      const uRad = rng();
      const theta = rng() * Math.PI * 2;
      const size = minSize + (maxSize - minSize) * Math.pow(rng(), power);

      polarSize[o] = uRad;
      polarSize[o + 1] = theta;
      polarSize[o + 2] = size;
      polarSize[o + 3] = rng();

      let ax = rng() * 2 - 1;
      let ay = rng() * 2 - 1;
      let az = rng() * 2 - 1;
      const len = Math.hypot(ax, ay, az) || 1;
      axisOrbit[o] = ax / len;
      axisOrbit[o + 1] = ay / len;
      axisOrbit[o + 2] = az / len;
      axisOrbit[o + 3] = rng();

      colorSeed[o] = rng();
      colorSeed[o + 1] = rng();
      colorSeed[o + 2] = rng();
      colorSeed[o + 3] = rng();
    }

    return {polarSize, axisOrbit, colorSeed};
  }

  function compileShader(gl, type, source) {
    const shader = gl.createShader(type);
    gl.shaderSource(shader, source);
    gl.compileShader(shader);
    if (!gl.getShaderParameter(shader, gl.COMPILE_STATUS)) {
      const log = gl.getShaderInfoLog(shader) || 'Shader compile error';
      gl.deleteShader(shader);
      throw new Error(log);
    }
    return shader;
  }

  function linkProgram(gl, vertSrc, fragSrc) {
    const vs = compileShader(gl, gl.VERTEX_SHADER, vertSrc);
    const fs = compileShader(gl, gl.FRAGMENT_SHADER, fragSrc);
    const program = gl.createProgram();
    gl.attachShader(program, vs);
    gl.attachShader(program, fs);
    gl.linkProgram(program);
    gl.deleteShader(vs);
    gl.deleteShader(fs);
    if (!gl.getProgramParameter(program, gl.LINK_STATUS)) {
      const log = gl.getProgramInfoLog(program) || 'Program link error';
      gl.deleteProgram(program);
      throw new Error(log);
    }
    return program;
  }

  function collectUniforms(gl, program, names) {
    const map = {};
    for (const name of names) {
      map[name] = gl.getUniformLocation(program, name);
    }
    return map;
  }

  function createDataTexture(gl, width, height, wrapS, wrapT, filter) {
    const tex = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, filter);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, filter);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, wrapS);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, wrapT);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, width, height, 0, gl.RGBA, gl.UNSIGNED_BYTE, null);
    return tex;
  }

  function createColorTex(gl, width, height, internalFmt, fmt, type, filter) {
    const tex = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, filter);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, filter);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texImage2D(gl.TEXTURE_2D, 0, internalFmt, width, height, 0, fmt, type, null);
    return tex;
  }

  function createDepthShadowFbo(gl, size) {
    const tex = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.DEPTH_COMPONENT24, size, size, 0, gl.DEPTH_COMPONENT, gl.UNSIGNED_INT, null);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_COMPARE_MODE, gl.COMPARE_REF_TO_TEXTURE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_COMPARE_FUNC, gl.LEQUAL);

    const fbo = gl.createFramebuffer();
    gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.TEXTURE_2D, tex, 0);
    gl.drawBuffers([gl.NONE]);
    gl.readBuffer(gl.NONE);

    const ok = gl.checkFramebufferStatus(gl.FRAMEBUFFER) === gl.FRAMEBUFFER_COMPLETE;
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    if (!ok) {
      gl.deleteFramebuffer(fbo);
      gl.deleteTexture(tex);
      return null;
    }
    return {fbo, tex, size};
  }

  function createSingleFbo(gl, width, height, useFloat, withDepth, filter = gl.LINEAR) {
    const tex = useFloat
      ? createColorTex(gl, width, height, gl.RGBA16F, gl.RGBA, gl.HALF_FLOAT, filter)
      : createColorTex(gl, width, height, gl.RGBA8, gl.RGBA, gl.UNSIGNED_BYTE, filter);
    const fbo = gl.createFramebuffer();
    gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, tex, 0);

    let depthRb = null;
    if (withDepth) {
      depthRb = gl.createRenderbuffer();
      gl.bindRenderbuffer(gl.RENDERBUFFER, depthRb);
      gl.renderbufferStorage(gl.RENDERBUFFER, gl.DEPTH_COMPONENT24, width, height);
      gl.framebufferRenderbuffer(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.RENDERBUFFER, depthRb);
    }

    const ok = gl.checkFramebufferStatus(gl.FRAMEBUFFER) === gl.FRAMEBUFFER_COMPLETE;
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    if (!ok) {
      gl.deleteFramebuffer(fbo);
      gl.deleteTexture(tex);
      if (depthRb) gl.deleteRenderbuffer(depthRb);
      return null;
    }
    return {fbo, tex, depthRb, width, height};
  }

  function createGBuffer(gl, width, height, useFloat) {
    const internalFmt = useFloat ? gl.RGBA16F : gl.RGBA8;
    const type = useFloat ? gl.HALF_FLOAT : gl.UNSIGNED_BYTE;
    const albedoTex = createColorTex(gl, width, height, internalFmt, gl.RGBA, type, gl.NEAREST);
    const normalTex = createColorTex(gl, width, height, internalFmt, gl.RGBA, type, gl.NEAREST);
    const posTex = createColorTex(gl, width, height, internalFmt, gl.RGBA, type, gl.NEAREST);

    const fbo = gl.createFramebuffer();
    gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, albedoTex, 0);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT1, gl.TEXTURE_2D, normalTex, 0);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT2, gl.TEXTURE_2D, posTex, 0);
    gl.drawBuffers([gl.COLOR_ATTACHMENT0, gl.COLOR_ATTACHMENT1, gl.COLOR_ATTACHMENT2]);

    const depthRb = gl.createRenderbuffer();
    gl.bindRenderbuffer(gl.RENDERBUFFER, depthRb);
    gl.renderbufferStorage(gl.RENDERBUFFER, gl.DEPTH_COMPONENT24, width, height);
    gl.framebufferRenderbuffer(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.RENDERBUFFER, depthRb);

    const ok = gl.checkFramebufferStatus(gl.FRAMEBUFFER) === gl.FRAMEBUFFER_COMPLETE;
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    if (!ok) {
      gl.deleteFramebuffer(fbo);
      gl.deleteTexture(albedoTex);
      gl.deleteTexture(normalTex);
      gl.deleteTexture(posTex);
      gl.deleteRenderbuffer(depthRb);
      return null;
    }
    return {fbo, albedoTex, normalTex, posTex, depthRb, width, height};
  }

  function createStaticBakeFbo(gl, useFloat32) {
    const geoTex = createColorTex(gl, STATE_W, STATE_H, useFloat32 ? gl.RGBA32F : gl.RGBA16F, gl.RGBA, useFloat32 ? gl.FLOAT : gl.HALF_FLOAT, gl.NEAREST);
    const lookTex = createColorTex(gl, STATE_W, STATE_H, gl.RGBA8, gl.RGBA, gl.UNSIGNED_BYTE, gl.NEAREST);
    const fbo = gl.createFramebuffer();
    gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, geoTex, 0);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT1, gl.TEXTURE_2D, lookTex, 0);
    gl.drawBuffers([gl.COLOR_ATTACHMENT0, gl.COLOR_ATTACHMENT1]);
    const ok = gl.checkFramebufferStatus(gl.FRAMEBUFFER) === gl.FRAMEBUFFER_COMPLETE;
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    if (!ok) {
      gl.deleteFramebuffer(fbo);
      gl.deleteTexture(geoTex);
      gl.deleteTexture(lookTex);
      return null;
    }
    return {fbo, geoTex, lookTex};
  }

  function createPhysicsPair(gl, useFloat32) {
    const internalFmt = useFloat32 ? gl.RGBA32F : gl.RGBA16F;
    const type = useFloat32 ? gl.FLOAT : gl.HALF_FLOAT;
    const makeTarget = () => {
      const posTex = createColorTex(gl, STATE_W, STATE_H, internalFmt, gl.RGBA, type, gl.NEAREST);
      const rotTex = createColorTex(gl, STATE_W, STATE_H, internalFmt, gl.RGBA, type, gl.NEAREST);
      const fbo = gl.createFramebuffer();
      gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
      gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, posTex, 0);
      gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT1, gl.TEXTURE_2D, rotTex, 0);
      gl.drawBuffers([gl.COLOR_ATTACHMENT0, gl.COLOR_ATTACHMENT1]);
      const ok = gl.checkFramebufferStatus(gl.FRAMEBUFFER) === gl.FRAMEBUFFER_COMPLETE;
      if (ok) {
        gl.clearColor(0, 0, 0, 0);
        gl.clear(gl.COLOR_BUFFER_BIT);
      }
      gl.bindFramebuffer(gl.FRAMEBUFFER, null);
      if (!ok) {
        gl.deleteFramebuffer(fbo);
        gl.deleteTexture(posTex);
        gl.deleteTexture(rotTex);
        return null;
      }
      return {fbo, posTex, rotTex};
    };
    const a = makeTarget();
    const b = makeTarget();
    if (!a || !b) return null;
    return [a, b];
  }

  function createSharedInstanceBuffers(gl, instances) {
    const polarBuf = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, polarBuf);
    gl.bufferData(gl.ARRAY_BUFFER, instances.polarSize, gl.STATIC_DRAW);

    const axisBuf = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, axisBuf);
    gl.bufferData(gl.ARRAY_BUFFER, instances.axisOrbit, gl.STATIC_DRAW);

    const colorBuf = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, colorBuf);
    gl.bufferData(gl.ARRAY_BUFFER, instances.colorSeed, gl.STATIC_DRAW);

    return {polarBuf, axisBuf, colorBuf};
  }

  function createRockVao(gl, mesh, sharedBufs) {
    const vao = gl.createVertexArray();
    gl.bindVertexArray(vao);

    const posBuf = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, posBuf);
    gl.bufferData(gl.ARRAY_BUFFER, mesh.pos, gl.STATIC_DRAW);
    gl.enableVertexAttribArray(0);
    gl.vertexAttribPointer(0, 3, gl.FLOAT, false, 0, 0);

    const normBuf = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, normBuf);
    gl.bufferData(gl.ARRAY_BUFFER, mesh.norm, gl.STATIC_DRAW);
    gl.enableVertexAttribArray(1);
    gl.vertexAttribPointer(1, 3, gl.FLOAT, false, 0, 0);

    gl.bindBuffer(gl.ARRAY_BUFFER, sharedBufs.polarBuf);
    gl.enableVertexAttribArray(2);
    gl.vertexAttribPointer(2, 4, gl.FLOAT, false, 0, 0);
    gl.vertexAttribDivisor(2, 1);

    gl.bindBuffer(gl.ARRAY_BUFFER, sharedBufs.axisBuf);
    gl.enableVertexAttribArray(3);
    gl.vertexAttribPointer(3, 4, gl.FLOAT, false, 0, 0);
    gl.vertexAttribDivisor(3, 1);

    gl.bindBuffer(gl.ARRAY_BUFFER, sharedBufs.colorBuf);
    gl.enableVertexAttribArray(4);
    gl.vertexAttribPointer(4, 4, gl.FLOAT, false, 0, 0);
    gl.vertexAttribDivisor(4, 1);

    gl.bindVertexArray(null);
    return {vao, vertexCount: mesh.vertexCount};
  }

  function createRenderer(canvas, audioField, engraving) {
    const gl = canvas.getContext('webgl2', {
      alpha: false,
      antialias: false,
      depth: false,
      stencil: false,
      powerPreference: 'high-performance',
      preserveDrawingBuffer: false
    });
    if (!gl) return null;

    const shaders = window.museObsidianShaders;
    const hasFloatFbo = Boolean(gl.getExtension('EXT_color_buffer_float'));
    const maxTexSize = gl.getParameter(gl.MAX_TEXTURE_SIZE) || 2048;
    const shadowSize = Math.min(SHADOW_SIZE, maxTexSize);

    const staticBakeProg = linkProgram(gl, shaders.FULLSCREEN_VERT, shaders.STATIC_BAKE_FRAG);
    const physicsProg = linkProgram(gl, shaders.FULLSCREEN_VERT, shaders.PHYSICS_FRAG);
    const surfaceProg = linkProgram(gl, shaders.FULLSCREEN_VERT, shaders.SURFACE_GBUF_FRAG);
    const shadowProg = linkProgram(gl, shaders.SHADOW_VERT, shaders.SHADOW_FRAG);
    const rockProg = linkProgram(gl, shaders.ROCK_GBUF_VERT, shaders.ROCK_GBUF_FRAG);
    const gtaoProg = linkProgram(gl, shaders.FULLSCREEN_VERT, shaders.GTAO_FRAG);
    const gtaoBlurProg = linkProgram(gl, shaders.FULLSCREEN_VERT, shaders.GTAO_BLUR_FRAG);
    const deferredLightProg = linkProgram(gl, shaders.FULLSCREEN_VERT, shaders.DEFERRED_LIGHT_FRAG);
    const bloomExtractProg = linkProgram(gl, shaders.FULLSCREEN_VERT, shaders.BLOOM_EXTRACT_FRAG);
    const kawaseDownProg = linkProgram(gl, shaders.FULLSCREEN_VERT, shaders.KAWASE_DOWN_FRAG);
    const kawaseUpProg = linkProgram(gl, shaders.FULLSCREEN_VERT, shaders.KAWASE_UP_FRAG);
    const compositeProg = linkProgram(gl, shaders.FULLSCREEN_VERT, shaders.COMPOSITE_FRAG);

    const staticBakeU = collectUniforms(gl, staticBakeProg, [
      'uDiscScale', 'uRingSeparation', 'uInitPolarTex', 'uInitSeedTex'
    ]);

    const physicsU = collectUniforms(gl, physicsProg, [
      'uDt', 'uTime', 'uMotionMode', 'uDiscScale', 'uAngularMod',
      'uRockScale', 'uBounceStrength', 'uRockMotion', 'uSpinStrength',
      'uHeroPerProto', 'uFinePerProto',
      'uPrevPosTex', 'uPrevRotTex', 'uInitPolarTex', 'uInitSeedTex',
      'uStaticGeoTex', 'uRadialSpecTex', 'uAngularTex'
    ]);

    const surfaceU = collectUniforms(gl, surfaceProg, [
      'uResolution', 'uDiscScale', 'uEngraveDepth', 'uLyricMix', 'uSurfaceColor', 'uEngraveTex'
    ]);

    const shadowU = collectUniforms(gl, shadowProg, [
      'uInstanceOffset', 'uRockScale', 'uIsGeometric',
      'uLightAngle', 'uLightElevation', 'uStatePosTex', 'uStateRotTex', 'uStaticGeoTex'
    ]);

    const rockU = collectUniforms(gl, rockProg, [
      'uResolution', 'uInstanceOffset', 'uRockScale',
      'uIsGeometric', 'uPaletteStrength', 'uColorModeId', 'uSurfaceColor',
      'uStatePosTex', 'uStateRotTex', 'uStaticGeoTex', 'uStaticLookTex', 'uSwatchTex'
    ]);

    const gtaoU = collectUniforms(gl, gtaoProg, ['uResolution', 'uAoStrength', 'uNormalRoughTex', 'uWorldPosMatTex']);
    const gtaoBlurU = collectUniforms(gl, gtaoBlurProg, ['uTexelStep', 'uAoTex']);
    const lightU = collectUniforms(gl, deferredLightProg, [
      'uLightAngle', 'uLightElevation', 'uShadowSoftness', 'uResolution', 'uSurfaceColor',
      'uAlbedoMetalTex', 'uNormalRoughTex', 'uWorldPosMatTex', 'uAoTex', 'uShadowMap'
    ]);

    const extractU = collectUniforms(gl, bloomExtractProg, ['uSceneTex', 'uTexelSize', 'uThreshold']);
    const downU = collectUniforms(gl, kawaseDownProg, ['uSourceTex', 'uTexelSize']);
    const upU = collectUniforms(gl, kawaseUpProg, ['uSourceTex', 'uTexelSize']);
    const compU = collectUniforms(gl, compositeProg, ['uSceneTex', 'uBloomTex', 'uBloomStrength', 'uVignette']);

    const fullscreenVao = gl.createVertexArray();

    const initPolarData = new Float32Array(STATE_W * STATE_H * 4);
    const initSeedData = new Uint8Array(STATE_W * STATE_H * 4);
    let globalRockOffset = 0;

    function packPrototypeInit(instances, count) {
      const start = globalRockOffset;
      for (let k = 0; k < count; k++) {
        const dst = (start + k) * 4;
        const src = k * 4;
        initPolarData[dst] = instances.polarSize[src];
        initPolarData[dst + 1] = instances.polarSize[src + 1];
        initPolarData[dst + 2] = instances.polarSize[src + 2];
        initPolarData[dst + 3] = instances.polarSize[src + 3];
        initSeedData[dst] = Math.round(instances.colorSeed[src] * 255);
        initSeedData[dst + 1] = Math.round(instances.colorSeed[src + 1] * 255);
        initSeedData[dst + 2] = Math.round(instances.colorSeed[src + 2] * 255);
        initSeedData[dst + 3] = Math.round(instances.colorSeed[src + 3] * 255);
      }
      globalRockOffset += count;
      return start;
    }

    const heroShared = [];
    for (let i = 0; i < HERO_PROTO_COUNT; i++) {
      const instances = generateRockInstances(MAX_HERO_PER_PROTO, 20260414 + i * 104729, 0.0034, 0.0092, 2.55);
      const offset = packPrototypeInit(instances, MAX_HERO_PER_PROTO);
      heroShared.push({bufs: createSharedInstanceBuffers(gl, instances), offset});
    }

    const fineShared = [];
    for (let i = 0; i < FINE_PROTO_COUNT; i++) {
      const instances = generateRockInstances(MAX_FINE_PER_PROTO, 709123 + i * 15485863, 0.0007, 0.0033, 2.35);
      const offset = packPrototypeInit(instances, MAX_FINE_PER_PROTO);
      fineShared.push({bufs: createSharedInstanceBuffers(gl, instances), offset});
    }

    const shapeSetCache = new Map();
    function getShapeSet(shapeName) {
      const key = ['crystal', 'cube', 'star', 'stone'].includes(shapeName) ? shapeName : 'crystal';
      if (shapeSetCache.has(key)) return shapeSetCache.get(key);
      const meshes = createShapeMeshes(key);
      const hero = meshes.hero.map((mesh, i) => ({...createRockVao(gl, mesh, heroShared[i].bufs), offset: heroShared[i].offset}));
      const fine = meshes.fine.map((mesh, i) => ({...createRockVao(gl, mesh, fineShared[i].bufs), offset: fineShared[i].offset}));
      const set = {hero, fine};
      shapeSetCache.set(key, set);
      return set;
    }
    getShapeSet('crystal');

    const initPolarTex = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, initPolarTex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA32F, STATE_W, STATE_H, 0, gl.RGBA, gl.FLOAT, initPolarData);

    const initSeedTex = gl.createTexture();
    gl.bindTexture(gl.TEXTURE_2D, initSeedTex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, STATE_W, STATE_H, 0, gl.RGBA, gl.UNSIGNED_BYTE, initSeedData);

    const staticBakeFbo = createStaticBakeFbo(gl, true) || createStaticBakeFbo(gl, false);
    const physicsTargets = createPhysicsPair(gl, true) || createPhysicsPair(gl, false);
    let bakedDiscScale = NaN;
    let bakedRingSep = NaN;
    let physicsIndex = 0;
    let physicsAcc = 0;

    const angularTex = createDataTexture(gl, audioField.ANGULAR_SIZE, 1, gl.REPEAT, gl.CLAMP_TO_EDGE, gl.LINEAR);
    const engraveTex = createDataTexture(gl, engraving.canvas.width, engraving.canvas.height, gl.CLAMP_TO_EDGE, gl.CLAMP_TO_EDGE, gl.LINEAR);
    const swatchTex = createDataTexture(gl, engraving.SWATCH_SIZE, engraving.SWATCH_SIZE, gl.CLAMP_TO_EDGE, gl.CLAMP_TO_EDGE, gl.NEAREST);
    const radialSpecTex = createDataTexture(gl, audioField.RADIAL_SIZE, 1, gl.CLAMP_TO_EDGE, gl.CLAMP_TO_EDGE, gl.LINEAR);

    const shadowFbo = createDepthShadowFbo(gl, shadowSize);

    let gBuffer = null;
    let aoFboA = null;
    let aoFboB = null;
    let hdrFbo = null;
    let bloomHalf = null;
    let bloomQuarter = null;
    let bloomEighth = null;
    let bloomUpQuarter = null;
    let bloomUpHalf = null;
    let width = 0;
    let height = 0;

    function disposeResizeTargets() {
      if (gBuffer) {
        gl.deleteFramebuffer(gBuffer.fbo);
        gl.deleteTexture(gBuffer.albedoTex);
        gl.deleteTexture(gBuffer.normalTex);
        gl.deleteTexture(gBuffer.posTex);
        gl.deleteRenderbuffer(gBuffer.depthRb);
        gBuffer = null;
      }
      for (const target of [aoFboA, aoFboB, hdrFbo, bloomHalf, bloomQuarter, bloomEighth, bloomUpQuarter, bloomUpHalf]) {
        if (!target) continue;
        gl.deleteFramebuffer(target.fbo);
        gl.deleteTexture(target.tex);
        if (target.depthRb) gl.deleteRenderbuffer(target.depthRb);
      }
      aoFboA = aoFboB = hdrFbo = bloomHalf = bloomQuarter = bloomEighth = bloomUpQuarter = bloomUpHalf = null;
    }

    function ensureSize(cssWidth, cssHeight, renderScale) {
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const targetW = Math.max(64, Math.round(cssWidth * dpr * renderScale));
      const targetH = Math.max(64, Math.round(cssHeight * dpr * renderScale));
      if (targetW === width && targetH === height && gBuffer) return false;
      width = targetW;
      height = targetH;
      canvas.width = width;
      canvas.height = height;

      disposeResizeTargets();
      gBuffer = createGBuffer(gl, width, height, hasFloatFbo);

      const hw = Math.max(32, width >> 1);
      const hh = Math.max(32, height >> 1);
      const qw = Math.max(16, width >> 2);
      const qh = Math.max(16, height >> 2);
      const ew = Math.max(8, width >> 3);
      const eh = Math.max(8, height >> 3);

      aoFboA = createSingleFbo(gl, hw, hh, hasFloatFbo, false, gl.LINEAR);
      aoFboB = createSingleFbo(gl, hw, hh, hasFloatFbo, false, gl.LINEAR);
      hdrFbo = createSingleFbo(gl, width, height, hasFloatFbo, false, gl.LINEAR);

      bloomHalf = createSingleFbo(gl, hw, hh, hasFloatFbo, false, gl.LINEAR);
      bloomQuarter = createSingleFbo(gl, qw, qh, hasFloatFbo, false, gl.LINEAR);
      bloomEighth = createSingleFbo(gl, ew, eh, hasFloatFbo, false, gl.LINEAR);
      bloomUpQuarter = createSingleFbo(gl, qw, qh, hasFloatFbo, false, gl.LINEAR);
      bloomUpHalf = createSingleFbo(gl, hw, hh, hasFloatFbo, false, gl.LINEAR);
      return true;
    }

    function uploadAudioTextures() {
      gl.activeTexture(gl.TEXTURE4);
      gl.bindTexture(gl.TEXTURE_2D, radialSpecTex);
      gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, audioField.RADIAL_SIZE, 1, gl.RGBA, gl.UNSIGNED_BYTE, audioField.radialSpecTex);

      gl.activeTexture(gl.TEXTURE5);
      gl.bindTexture(gl.TEXTURE_2D, angularTex);
      gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, audioField.ANGULAR_SIZE, 1, gl.RGBA, gl.UNSIGNED_BYTE, audioField.angularTex);
    }

    function uploadOverlayTextures(engraveDirty, swatchDirty) {
      gl.activeTexture(gl.TEXTURE2);
      gl.bindTexture(gl.TEXTURE_2D, engraveTex);
      if (engraveDirty) {
        gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, gl.RGBA, gl.UNSIGNED_BYTE, engraving.canvas);
      }

      gl.activeTexture(gl.TEXTURE3);
      gl.bindTexture(gl.TEXTURE_2D, swatchTex);
      if (swatchDirty) {
        gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, engraving.SWATCH_SIZE, engraving.SWATCH_SIZE, gl.RGBA, gl.UNSIGNED_BYTE, engraving.swatchData);
      }
    }

    function colorModeId(mode) {
      if (mode === 'white') return 0;
      if (mode === 'artwork') return 1;
      if (mode === 'obsidian') return 2;
      return 3;
    }

    function motionModeId(mode) {
      if (mode === 'wave') return 1;
      if (mode === 'hybrid') return 2;
      return 0;
    }

    function ensureStaticBake(settings) {
      if (!staticBakeFbo) return;
      if (bakedDiscScale === settings.discScale && bakedRingSep === settings.ringSeparation) return;
      bakedDiscScale = settings.discScale;
      bakedRingSep = settings.ringSeparation;

      gl.disable(gl.BLEND);
      gl.disable(gl.DEPTH_TEST);
      gl.disable(gl.CULL_FACE);
      gl.bindFramebuffer(gl.FRAMEBUFFER, staticBakeFbo.fbo);
      gl.viewport(0, 0, STATE_W, STATE_H);
      gl.useProgram(staticBakeProg);
      gl.bindVertexArray(fullscreenVao);

      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, initPolarTex);
      gl.activeTexture(gl.TEXTURE1);
      gl.bindTexture(gl.TEXTURE_2D, initSeedTex);

      gl.uniform1f(staticBakeU.uDiscScale, settings.discScale);
      gl.uniform1f(staticBakeU.uRingSeparation, settings.ringSeparation);
      gl.uniform1i(staticBakeU.uInitPolarTex, 0);
      gl.uniform1i(staticBakeU.uInitSeedTex, 1);
      gl.drawArrays(gl.TRIANGLES, 0, 3);
      gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    }

    function stepPhysics(timestamp, delta, settings) {
      if (!physicsTargets || !staticBakeFbo) return;
      ensureStaticBake(settings);
      uploadAudioTextures();

      const dt = Math.max(0, Math.min(0.1, Number(delta) || 0));
      physicsAcc = Math.min(physicsAcc + dt, PHYSICS_STEP * 6);
      const substeps = dt === 0 && physicsAcc === 0 ? 1 : Math.floor(physicsAcc / PHYSICS_STEP);
      if (substeps <= 0) return;

      const total = settings.rockCount;
      const heroTotal = Math.round(total * 0.10);
      const fineTotal = Math.max(0, total - heroTotal);
      const heroPerProto = Math.max(1, Math.min(MAX_HERO_PER_PROTO, Math.ceil(heroTotal / HERO_PROTO_COUNT)));
      const finePerProto = Math.max(1, Math.min(MAX_FINE_PER_PROTO, Math.ceil(fineTotal / FINE_PROTO_COUNT)));

      const motionId = motionModeId(settings.motionMode);
      gl.disable(gl.BLEND);
      gl.disable(gl.DEPTH_TEST);
      gl.disable(gl.CULL_FACE);
      gl.viewport(0, 0, STATE_W, STATE_H);
      gl.useProgram(physicsProg);
      gl.bindVertexArray(fullscreenVao);

      gl.activeTexture(gl.TEXTURE2);
      gl.bindTexture(gl.TEXTURE_2D, initPolarTex);
      gl.activeTexture(gl.TEXTURE3);
      gl.bindTexture(gl.TEXTURE_2D, initSeedTex);
      gl.activeTexture(gl.TEXTURE6);
      gl.bindTexture(gl.TEXTURE_2D, staticBakeFbo.geoTex);

      gl.uniform1f(physicsU.uDt, PHYSICS_STEP);
      gl.uniform1f(physicsU.uMotionMode, motionId);
      gl.uniform1f(physicsU.uDiscScale, settings.discScale);
      gl.uniform1f(physicsU.uAngularMod, settings.angularModulation);
      gl.uniform1f(physicsU.uRockScale, settings.rockScale);
      gl.uniform1f(physicsU.uBounceStrength, settings.bounceStrength);
      gl.uniform1f(physicsU.uRockMotion, settings.rockMotion);
      gl.uniform1f(physicsU.uSpinStrength, settings.spinStrength);
      gl.uniform1i(physicsU.uHeroPerProto, heroPerProto);
      gl.uniform1i(physicsU.uFinePerProto, finePerProto);
      gl.uniform1i(physicsU.uPrevPosTex, 0);
      gl.uniform1i(physicsU.uPrevRotTex, 1);
      gl.uniform1i(physicsU.uInitPolarTex, 2);
      gl.uniform1i(physicsU.uInitSeedTex, 3);
      gl.uniform1i(physicsU.uRadialSpecTex, 4);
      gl.uniform1i(physicsU.uAngularTex, 5);
      gl.uniform1i(physicsU.uStaticGeoTex, 6);

      for (let s = 0; s < substeps; s++) {
        const src = physicsTargets[physicsIndex];
        const dst = physicsTargets[1 - physicsIndex];
        gl.bindFramebuffer(gl.FRAMEBUFFER, dst.fbo);
        gl.activeTexture(gl.TEXTURE0);
        gl.bindTexture(gl.TEXTURE_2D, src.posTex);
        gl.activeTexture(gl.TEXTURE1);
        gl.bindTexture(gl.TEXTURE_2D, src.rotTex);
        gl.uniform1f(physicsU.uTime, timestamp - (substeps - 1 - s) * PHYSICS_STEP);
        gl.drawArrays(gl.TRIANGLES, 0, 3);
        physicsIndex = 1 - physicsIndex;
      }

      if (dt > 0) physicsAcc = Math.max(0, physicsAcc - substeps * PHYSICS_STEP);
      gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    }

    function drawAllRocks(shapeSet, offsetUniform, heroCountPerProto, fineCountPerProto) {
      for (let i = 0; i < HERO_PROTO_COUNT; i++) {
        gl.uniform1i(offsetUniform, shapeSet.hero[i].offset);
        gl.bindVertexArray(shapeSet.hero[i].vao);
        gl.drawArraysInstanced(gl.TRIANGLES, 0, shapeSet.hero[i].vertexCount, heroCountPerProto);
      }
      for (let i = 0; i < FINE_PROTO_COUNT; i++) {
        gl.uniform1i(offsetUniform, shapeSet.fine[i].offset);
        gl.bindVertexArray(shapeSet.fine[i].vao);
        gl.drawArraysInstanced(gl.TRIANGLES, 0, shapeSet.fine[i].vertexCount, fineCountPerProto);
      }
    }

    function render(timestamp, settings, audioState, engraveState) {
      if (!gBuffer || !shadowFbo || !aoFboA || !aoFboB || !hdrFbo || !physicsTargets || !staticBakeFbo) return;
      ensureStaticBake(settings);
      uploadOverlayTextures(engraveState.engraveDirty, engraveState.swatchDirty);

      const curState = physicsTargets[physicsIndex];
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, curState.posTex);
      gl.activeTexture(gl.TEXTURE1);
      gl.bindTexture(gl.TEXTURE_2D, curState.rotTex);
      gl.activeTexture(gl.TEXTURE4);
      gl.bindTexture(gl.TEXTURE_2D, staticBakeFbo.geoTex);
      gl.activeTexture(gl.TEXTURE5);
      gl.bindTexture(gl.TEXTURE_2D, staticBakeFbo.lookTex);

      const shapeSet = getShapeSet(settings.particleShape);
      const isGeometric = settings.particleShape === 'stone' ? 0.0 : 1.0;

      const total = settings.rockCount;
      const heroTotal = Math.round(total * 0.10);
      const fineTotal = Math.max(0, total - heroTotal);
      const heroPerProto = Math.max(1, Math.min(MAX_HERO_PER_PROTO, Math.ceil(heroTotal / HERO_PROTO_COUNT)));
      const finePerProto = Math.max(1, Math.min(MAX_FINE_PER_PROTO, Math.ceil(fineTotal / FINE_PROTO_COUNT)));

      const surf = engraveState.surfaceColor;
      const modeId = colorModeId(settings.colorMode);

      gl.disable(gl.BLEND);
      gl.enable(gl.DEPTH_TEST);
      gl.depthFunc(gl.LEQUAL);
      gl.depthMask(true);
      gl.enable(gl.CULL_FACE);
      gl.cullFace(gl.BACK);

      gl.bindFramebuffer(gl.FRAMEBUFFER, shadowFbo.fbo);
      gl.viewport(0, 0, shadowFbo.size, shadowFbo.size);
      gl.colorMask(false, false, false, false);
      gl.clearDepth(1.0);
      gl.clear(gl.DEPTH_BUFFER_BIT);

      gl.useProgram(shadowProg);
      gl.uniform1f(shadowU.uRockScale, settings.rockScale);
      gl.uniform1f(shadowU.uIsGeometric, isGeometric);
      gl.uniform1f(shadowU.uLightAngle, settings.lightAngle);
      gl.uniform1f(shadowU.uLightElevation, settings.lightElevation);
      gl.uniform1i(shadowU.uStatePosTex, 0);
      gl.uniform1i(shadowU.uStateRotTex, 1);
      gl.uniform1i(shadowU.uStaticGeoTex, 4);

      drawAllRocks(shapeSet, shadowU.uInstanceOffset, heroPerProto, finePerProto);
      gl.colorMask(true, true, true, true);

      gl.bindFramebuffer(gl.FRAMEBUFFER, gBuffer.fbo);
      gl.viewport(0, 0, width, height);
      gl.clearDepth(1.0);
      gl.clear(gl.DEPTH_BUFFER_BIT);
      gl.disable(gl.CULL_FACE);

      gl.useProgram(surfaceProg);
      gl.uniform2f(surfaceU.uResolution, width, height);
      gl.uniform1f(surfaceU.uDiscScale, settings.discScale);
      gl.uniform1f(surfaceU.uEngraveDepth, settings.engraveDepth);
      gl.uniform1f(surfaceU.uLyricMix, engraveState.lyricMix);
      gl.uniform3f(surfaceU.uSurfaceColor, surf[0], surf[1], surf[2]);
      gl.uniform1i(surfaceU.uEngraveTex, 2);

      gl.bindVertexArray(fullscreenVao);
      gl.drawArrays(gl.TRIANGLES, 0, 3);

      gl.enable(gl.CULL_FACE);
      gl.useProgram(rockProg);
      gl.uniform2f(rockU.uResolution, width, height);
      gl.uniform1f(rockU.uRockScale, settings.rockScale);
      gl.uniform1f(rockU.uIsGeometric, isGeometric);
      gl.uniform1f(rockU.uPaletteStrength, settings.paletteStrength);
      gl.uniform1f(rockU.uColorModeId, modeId);
      gl.uniform3f(rockU.uSurfaceColor, surf[0], surf[1], surf[2]);
      gl.uniform1i(rockU.uStatePosTex, 0);
      gl.uniform1i(rockU.uStateRotTex, 1);
      gl.uniform1i(rockU.uSwatchTex, 3);
      gl.uniform1i(rockU.uStaticGeoTex, 4);
      gl.uniform1i(rockU.uStaticLookTex, 5);

      drawAllRocks(shapeSet, rockU.uInstanceOffset, heroPerProto, finePerProto);

      gl.disable(gl.DEPTH_TEST);
      gl.disable(gl.CULL_FACE);
      gl.bindVertexArray(fullscreenVao);

      gl.bindFramebuffer(gl.FRAMEBUFFER, aoFboA.fbo);
      gl.viewport(0, 0, aoFboA.width, aoFboA.height);
      gl.useProgram(gtaoProg);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, gBuffer.normalTex);
      gl.activeTexture(gl.TEXTURE1);
      gl.bindTexture(gl.TEXTURE_2D, gBuffer.posTex);
      gl.uniform2f(gtaoU.uResolution, aoFboA.width, aoFboA.height);
      gl.uniform1f(gtaoU.uAoStrength, settings.aoStrength);
      gl.uniform1i(gtaoU.uNormalRoughTex, 0);
      gl.uniform1i(gtaoU.uWorldPosMatTex, 1);
      gl.drawArrays(gl.TRIANGLES, 0, 3);

      gl.bindFramebuffer(gl.FRAMEBUFFER, aoFboB.fbo);
      gl.useProgram(gtaoBlurProg);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, aoFboA.tex);
      gl.uniform1i(gtaoBlurU.uAoTex, 0);
      gl.uniform2f(gtaoBlurU.uTexelStep, 1.0 / aoFboA.width, 0.0);
      gl.drawArrays(gl.TRIANGLES, 0, 3);

      gl.bindFramebuffer(gl.FRAMEBUFFER, aoFboA.fbo);
      gl.bindTexture(gl.TEXTURE_2D, aoFboB.tex);
      gl.uniform2f(gtaoBlurU.uTexelStep, 0.0, 1.0 / aoFboA.height);
      gl.drawArrays(gl.TRIANGLES, 0, 3);

      gl.bindFramebuffer(gl.FRAMEBUFFER, hdrFbo.fbo);
      gl.viewport(0, 0, width, height);
      gl.useProgram(deferredLightProg);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, gBuffer.albedoTex);
      gl.activeTexture(gl.TEXTURE1);
      gl.bindTexture(gl.TEXTURE_2D, gBuffer.normalTex);
      gl.activeTexture(gl.TEXTURE2);
      gl.bindTexture(gl.TEXTURE_2D, gBuffer.posTex);
      gl.activeTexture(gl.TEXTURE3);
      gl.bindTexture(gl.TEXTURE_2D, aoFboA.tex);
      gl.activeTexture(gl.TEXTURE4);
      gl.bindTexture(gl.TEXTURE_2D, shadowFbo.tex);

      gl.uniform1f(lightU.uLightAngle, settings.lightAngle);
      gl.uniform1f(lightU.uLightElevation, settings.lightElevation);
      gl.uniform1f(lightU.uShadowSoftness, settings.shadowSoftness);
      gl.uniform2f(lightU.uResolution, width, height);
      gl.uniform3f(lightU.uSurfaceColor, surf[0], surf[1], surf[2]);
      gl.uniform1i(lightU.uAlbedoMetalTex, 0);
      gl.uniform1i(lightU.uNormalRoughTex, 1);
      gl.uniform1i(lightU.uWorldPosMatTex, 2);
      gl.uniform1i(lightU.uAoTex, 3);
      gl.uniform1i(lightU.uShadowMap, 4);
      gl.drawArrays(gl.TRIANGLES, 0, 3);

      if (settings.bloomStrength > 0.005) {
        const surfLuma = surf[0] * 0.2126 + surf[1] * 0.7152 + surf[2] * 0.0722;
        const bloomThreshold = surfLuma < 0.15 ? 0.88 : 1.24;
        gl.bindFramebuffer(gl.FRAMEBUFFER, bloomHalf.fbo);
        gl.viewport(0, 0, bloomHalf.width, bloomHalf.height);
        gl.useProgram(bloomExtractProg);
        gl.activeTexture(gl.TEXTURE0);
        gl.bindTexture(gl.TEXTURE_2D, hdrFbo.tex);
        gl.uniform1i(extractU.uSceneTex, 0);
        gl.uniform2f(extractU.uTexelSize, 1.0 / width, 1.0 / height);
        gl.uniform1f(extractU.uThreshold, bloomThreshold);
        gl.drawArrays(gl.TRIANGLES, 0, 3);

        gl.bindFramebuffer(gl.FRAMEBUFFER, bloomQuarter.fbo);
        gl.viewport(0, 0, bloomQuarter.width, bloomQuarter.height);
        gl.useProgram(kawaseDownProg);
        gl.bindTexture(gl.TEXTURE_2D, bloomHalf.tex);
        gl.uniform1i(downU.uSourceTex, 0);
        gl.uniform2f(downU.uTexelSize, 1.0 / bloomHalf.width, 1.0 / bloomHalf.height);
        gl.drawArrays(gl.TRIANGLES, 0, 3);

        gl.bindFramebuffer(gl.FRAMEBUFFER, bloomEighth.fbo);
        gl.viewport(0, 0, bloomEighth.width, bloomEighth.height);
        gl.bindTexture(gl.TEXTURE_2D, bloomQuarter.tex);
        gl.uniform2f(downU.uTexelSize, 1.0 / bloomQuarter.width, 1.0 / bloomQuarter.height);
        gl.drawArrays(gl.TRIANGLES, 0, 3);

        gl.bindFramebuffer(gl.FRAMEBUFFER, bloomUpQuarter.fbo);
        gl.viewport(0, 0, bloomUpQuarter.width, bloomUpQuarter.height);
        gl.useProgram(kawaseUpProg);
        gl.bindTexture(gl.TEXTURE_2D, bloomEighth.tex);
        gl.uniform1i(upU.uSourceTex, 0);
        gl.uniform2f(upU.uTexelSize, 1.0 / bloomEighth.width, 1.0 / bloomEighth.height);
        gl.drawArrays(gl.TRIANGLES, 0, 3);

        gl.bindFramebuffer(gl.FRAMEBUFFER, bloomUpHalf.fbo);
        gl.viewport(0, 0, bloomUpHalf.width, bloomUpHalf.height);
        gl.bindTexture(gl.TEXTURE_2D, bloomUpQuarter.tex);
        gl.uniform2f(upU.uTexelSize, 1.0 / bloomUpQuarter.width, 1.0 / bloomUpQuarter.height);
        gl.drawArrays(gl.TRIANGLES, 0, 3);
      }

      gl.bindFramebuffer(gl.FRAMEBUFFER, null);
      gl.viewport(0, 0, width, height);
      gl.useProgram(compositeProg);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, hdrFbo.tex);
      gl.uniform1i(compU.uSceneTex, 0);
      gl.activeTexture(gl.TEXTURE1);
      gl.bindTexture(gl.TEXTURE_2D, bloomUpHalf.tex);
      gl.uniform1i(compU.uBloomTex, 1);
      gl.uniform1f(compU.uBloomStrength, settings.bloomStrength);
      gl.uniform1f(compU.uVignette, settings.vignette);
      gl.drawArrays(gl.TRIANGLES, 0, 3);
    }

    return {
      gl,
      ensureSize,
      stepPhysics,
      render,
      dispose: disposeResizeTargets
    };
  }

  window.museObsidianRenderer = Object.freeze({createRenderer});
})();
