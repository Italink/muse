import argparse
import json
import math
import os
import sys
import time

import av
import numpy as np
from PIL import Image, ImageDraw


def parse_roi(roi_str):
    if not roi_str:
        return None
    parts = [float(x.strip()) for x in roi_str.split(",")]
    if len(parts) != 4:
        raise ValueError("ROI must be x0,y0,x1,y1 in normalized [0, 1] coordinates")
    x0, y0, x1, y1 = parts
    if not (0.0 <= x0 < x1 <= 1.0 and 0.0 <= y0 < y1 <= 1.0):
        raise ValueError("Invalid ROI bounds; require 0 <= x0 < x1 <= 1 and 0 <= y0 < y1 <= 1")
    return (x0, y0, x1, y1)


def decode_proxy(path, target_w=320):
    container = av.open(path)
    stream = container.streams.video[0]
    fps = stream.average_rate
    W, H = stream.width, stream.height
    stride = max(1, int(round(W / float(target_w))))
    frames = []
    for frame in container.decode(video=0):
        arr = frame.to_ndarray(format="rgb24")[::stride, ::stride].astype(np.float32)
        frames.append(arr)
    container.close()
    if len(frames) < 16:
        raise RuntimeError(f"Video too short ({len(frames)} frames) for loop closing")
    return np.stack(frames, axis=0), fps, W, H


def detect_active_bounds(proxy, head_override=None, tail_override=None):
    T = proxy.shape[0]
    adjs = np.mean(np.abs(proxy[1:] - proxy[:-1]), axis=(1, 2, 3))
    mid_lo, mid_hi = int(T * 0.15), max(int(T * 0.15) + 1, int(T * 0.85))
    median_adj = float(np.median(adjs[mid_lo:mid_hi]))
    thresh = max(0.45, 0.45 * median_adj)

    if head_override is not None:
        head_start = int(head_override)
    else:
        head_start = 0
        for idx in range(min(T // 3, len(adjs))):
            if adjs[idx] >= thresh:
                head_start = idx
                break
        head_start = min(T // 3, head_start + 4)

    if tail_override is not None:
        tail_end = int(tail_override)
    else:
        tail_end = T - 1
        for idx in range(len(adjs) - 1, max(T // 2, 0), -1):
            if adjs[idx] >= thresh:
                tail_end = idx + 1
                break
        tail_end = max(head_start + 16, tail_end - 4)

    return head_start, tail_end, adjs, median_adj


def compute_roi_velocity(proxy, roi):
    T, sH, sW, _ = proxy.shape
    x0, y0, x1, y1 = roi
    ry0, ry1 = int(sH * y0), max(int(sH * y0) + 8, int(sH * y1))
    rx0, rx1 = int(sW * x0), max(int(sW * x0) + 8, int(sW * x1))
    gray = proxy[:, ry0:ry1, rx0:rx1].mean(axis=3)

    dys = np.zeros(T - 1, dtype=np.float32)
    dxs = np.zeros(T - 1, dtype=np.float32)
    for t in range(T - 1):
        a = gray[t] - gray[t].mean()
        b = gray[t + 1] - gray[t + 1].mean()
        fa = np.fft.rfft2(a)
        fb = np.fft.rfft2(b)
        cross = fa * np.conj(fb)
        cc = np.fft.fftshift(np.fft.irfft2(cross / (np.abs(cross) + 1e-6), s=a.shape))
        cy, cx = a.shape[0] // 2, a.shape[1] // 2
        rad = min(6, cy - 1, cx - 1)
        win = cc[cy - rad : cy + rad + 1, cx - rad : cx + rad + 1]
        py, px = np.unravel_index(np.argmax(win), win.shape)
        sy = 0.0
        if 0 < py < win.shape[0] - 1:
            denom = win[py - 1, px] - 2.0 * win[py, px] + win[py + 1, px]
            if abs(denom) > 1e-9:
                sy = 0.5 * (win[py - 1, px] - win[py + 1, px]) / denom
        sx = 0.0
        if 0 < px < win.shape[1] - 1:
            denom = win[py, px - 1] - 2.0 * win[py, px] + win[py, px + 1]
            if abs(denom) > 1e-9:
                sx = 0.5 * (win[py, px - 1] - win[py, px + 1]) / denom
        dys[t] = -((py - rad) + sy)
        dxs[t] = -((px - rad) + sx)

    kernel = np.ones(5, dtype=np.float32) / 5.0
    vy = np.convolve(dys, kernel, mode="same")
    vx = np.convolve(dxs, kernel, mode="same")
    turning_points = [
        int(i)
        for i in range(4, len(vy) - 5)
        if vy[i] * vy[i + 1] <= 0.0 and not (vy[i] == 0.0 and vy[i - 1] * vy[i + 1] > 0.0)
    ]
    return vx, vy, turning_points


def search_best_loop_windows(proxy, fps_f, morph_k, head_min, tail_max, min_sec, max_sec, roi=None, top_n=8):
    T, sH, sW, _ = proxy.shape
    min_L = max(morph_k + 4, int(round(min_sec * fps_f)))
    max_L = min(tail_max - morph_k - head_min, int(round(max_sec * fps_f)))
    if max_L < min_L:
        raise RuntimeError(
            f"Active range [{head_min}..{tail_max}] ({(tail_max - head_min) / fps_f:.2f}s) "
            f"is too short for min_sec={min_sec}s + morph_k={morph_k} frames. "
            f"Reduce --min-sec or generate a longer source clip."
        )

    # Downsample further for fast O(T^2) pairwise appearance and velocity matrix
    ds = max(1, int(round(sW / 96.0)))
    tiny = proxy[:, ::ds, ::ds, :]  # (T, h, w, 3)
    vel_tiny = np.zeros_like(tiny)
    vel_tiny[:-1] = tiny[1:] - tiny[:-1]
    vel_tiny[-1] = vel_tiny[-2]

    flat_pos = tiny.reshape(T, -1)
    flat_vel = vel_tiny.reshape(T, -1)

    if roi is not None:
        x0, y0, x1, y1 = roi
        ry0, ry1 = int(tiny.shape[1] * y0), max(int(tiny.shape[1] * y0) + 1, int(tiny.shape[1] * y1))
        rx0, rx1 = int(tiny.shape[2] * x0), max(int(tiny.shape[2] * x0) + 1, int(tiny.shape[2] * x1))
        flat_roi = tiny[:, ry0:ry1, rx0:rx1, :].reshape(T, -1)
        vx, vy, turning_points = compute_roi_velocity(proxy, roi)
    else:
        flat_roi = None
        vx, vy, turning_points = None, None, []

    u = (np.arange(morph_k, dtype=np.float32) + 1.0) / float(morph_k + 1)
    weights = np.sin(math.pi * u) ** 2
    weights = weights / weights.sum()

    # Precompute pairwise L1 distances along valid frame indices [head_min .. tail_max]
    n_span = tail_max - head_min + 1
    pos_sub = flat_pos[head_min : tail_max + 1]
    vel_sub = flat_vel[head_min : tail_max + 1]

    # Compute diagonal-wise scores for each candidate loop length L
    candidates = []
    for L in range(min_L, max_L + 1):
        max_start = n_span - morph_k - L
        if max_start < 0:
            continue
        # Element-wise L1 between indices [0 .. n_span-1-L] and [L .. n_span-1]
        m = n_span - L
        d_pos = np.mean(np.abs(pos_sub[:m] - pos_sub[L : L + m]), axis=1)
        d_vel = np.mean(np.abs(vel_sub[:m] - vel_sub[L : L + m]), axis=1)
        if flat_roi is not None:
            roi_sub = flat_roi[head_min : tail_max + 1]
            d_roi = np.mean(np.abs(roi_sub[:m] - roi_sub[L : L + m]), axis=1)
        else:
            d_roi = d_pos

        # Weighted K-frame moving average along valid start offsets
        win_pos = np.convolve(d_pos, weights[::-1], mode="valid")
        win_vel = np.convolve(d_vel, weights[::-1], mode="valid")
        win_roi = np.convolve(d_roi, weights[::-1], mode="valid")

        for off in range(len(win_pos)):
            i = head_min + off
            j = i + L
            ma = float(win_pos[off])
            mv = float(win_vel[off])
            mr = float(win_roi[off])

            v_corr = 0.0
            v_l1 = 0.0
            if vy is not None and j + morph_k - 1 < len(vy):
                v1 = vy[j : j + morph_k]
                v2 = vy[i : i + morph_k]
                if v1.std() > 1e-4 and v2.std() > 1e-4:
                    v_corr = float(np.corrcoef(v1, v2)[0, 1])
                v_l1 = float(np.mean(np.abs(v1 - v2)))
                score = ma + 0.6 * mr + 0.5 * mv + 10.0 * v_l1 + 2.0 * (1.0 - max(-1.0, v_corr))
            else:
                score = ma + 0.8 * mv

            candidates.append(
                {
                    "score": score,
                    "head_start": int(i),
                    "tail_start": int(j),
                    "loop_frames": int(L),
                    "loop_sec": float(L / fps_f),
                    "mad_all": ma,
                    "mad_roi": mr,
                    "mad_vel": mv,
                    "v_corr": v_corr,
                    "v_l1": v_l1,
                }
            )

    candidates.sort(key=lambda item: item["score"])
    # Deduplicate nearby windows so top_n shows genuinely distinct loop candidates
    distinct = []
    for cand in candidates:
        too_close = False
        for kept in distinct:
            if abs(cand["loop_frames"] - kept["loop_frames"]) <= 4 and abs(cand["head_start"] - kept["head_start"]) <= 8:
                too_close = True
                break
        if not too_close:
            distinct.append(cand)
        if len(distinct) >= top_n:
            break
    return distinct, turning_points


def smootherstep(u):
    return u * u * u * (u * (u * 6.0 - 15.0) + 10.0)


def load_audio_resampled(path):
    container = av.open(path)
    if len(container.streams.audio) == 0:
        container.close()
        return None, 48000, "stereo"
    stream = container.streams.audio[0]
    rate = stream.rate
    layout = stream.layout.name
    resampler = av.AudioResampler(format="fltp", layout=layout, rate=rate)
    chunks = []
    for pkt in container.demux(stream):
        for af in pkt.decode():
            for rf in resampler.resample(af):
                chunks.append(rf.to_ndarray())
    for rf in resampler.resample(None):
        chunks.append(rf.to_ndarray())
    container.close()
    if not chunks:
        return None, rate, layout
    return np.concatenate(chunks, axis=1).astype(np.float32), rate, layout


def encode_video(output_path, frames, fps, width, height, crf=None, codec=None, audio=None, audio_rate=48000, audio_layout="stereo"):
    ext = os.path.splitext(output_path)[1].lower()
    if codec is None:
        codec = "libvpx-vp9" if ext == ".webm" else "libx264"

    fps_int = max(1, int(round(float(fps))))
    container_opts = {"movflags": "faststart"} if ext in (".mp4", ".mov", ".m4v") else {}
    out_c = av.open(output_path, mode="w", options=container_opts)
    out_v = out_c.add_stream(codec, rate=fps)
    out_v.width = width
    out_v.height = height
    out_v.pix_fmt = "yuv420p"

    if codec == "libvpx-vp9":
        vp9_crf = str(24 if crf is None else crf)
        out_v.bit_rate = 0
        out_v.options = {"crf": vp9_crf, "b": "0", "g": str(fps_int), "row-mt": "1", "deadline": "good", "cpu-used": "2"}
    else:
        h264_crf = str(12 if crf is None else crf)
        out_v.options = {"crf": h264_crf, "preset": "medium", "g": str(fps_int), "bf": "0"}

    out_a = None
    if audio is not None:
        a_codec = "libopus" if ext == ".webm" else "aac"
        out_a = out_c.add_stream(a_codec, rate=audio_rate)
        out_a.bit_rate = 192000

    for idx, arr in enumerate(frames):
        vf = av.VideoFrame.from_ndarray(arr, format="rgb24")
        vf.pts = idx
        for pkt in out_v.encode(vf):
            out_c.mux(pkt)
    for pkt in out_v.encode(None):
        out_c.mux(pkt)

    if out_a is not None and audio is not None:
        pos = 0
        total = audio.shape[1]
        frame_size = 960 if ext == ".webm" else 1024
        while pos < total:
            chunk = audio[:, pos : pos + frame_size]
            af = av.AudioFrame.from_ndarray(np.ascontiguousarray(chunk), format="fltp", layout=audio_layout)
            af.sample_rate = audio_rate
            af.pts = pos
            for pkt in out_a.encode(af):
                out_c.mux(pkt)
            pos += chunk.shape[1]
        for pkt in out_a.encode(None):
            out_c.mux(pkt)

    out_c.close()


def compute_loop_qc(frames, morph_k=0):
    stride = max(1, frames[0].shape[1] // 416)
    small = np.stack([f[::stride, ::stride].astype(np.float32) for f in frames], axis=0)
    adjs = np.mean(np.abs(small[1:] - small[:-1]), axis=(1, 2, 3))
    wrap_mad = float(np.mean(np.abs(small[0] - small[-1])))
    all_steps = np.append(adjs, wrap_mad)
    rgb_means = small.mean(axis=(1, 2))
    wrap_rgb = np.abs(rgb_means[-1] - rgb_means[0])
    odd_e = float(adjs[0::2].mean())
    even_e = float(adjs[1::2].mean())
    on_twos = max(odd_e, even_e) / (min(odd_e, even_e) + 1e-6)

    qc = {
        "frames": len(frames),
        "adj_mean": float(all_steps.mean()),
        "adj_min": float(all_steps.min()),
        "adj_p95": float(np.percentile(all_steps, 95)),
        "adj_max": float(all_steps.max()),
        "wrap_mad": wrap_mad,
        "wrap_drgb": [round(float(x), 3) for x in wrap_rgb],
        "wrap_drgb_max": float(wrap_rgb.max()),
        "on_twos": float(on_twos),
    }
    if morph_k > 0 and len(frames) > morph_k + 2:
        raw_part = adjs[: len(frames) - morph_k - 1]
        morph_part = all_steps[len(frames) - morph_k - 1 :]
        qc["raw_mean"] = float(raw_part.mean())
        qc["raw_p95"] = float(np.percentile(raw_part, 95))
        qc["raw_max"] = float(raw_part.max())
        qc["morph_mean"] = float(morph_part.mean())
        qc["morph_max"] = float(morph_part.max())
    return qc


def save_triptych(imgA, imgM, imgB, box, path, label_mid):
    y0, y1, x0, x1 = box
    cw, ch = x1 - x0, y1 - y0
    pad, hdr = 8, 28
    canvas = Image.new("RGB", (cw * 3 + pad * 4, ch + hdr + pad * 2), (12, 16, 24))
    draw = ImageDraw.Draw(canvas)
    for idx, (im, label) in enumerate([(imgA, "Tail A"), (imgM, label_mid), (imgB, "Head B")]):
        x = pad + idx * (cw + pad)
        draw.text((x + 4, 6), label, fill=(140, 235, 225))
        canvas.paste(Image.fromarray(im[y0:y1, x0:x1]), (x, hdr + pad))
    canvas.save(path)


def save_strip(loop_frames, indices, morph_start, path):
    L = len(loop_frames)
    H, W = loop_frames[0].shape[:2]
    tw = 360
    th = max(64, int(round(tw * H / float(W))))
    pad, hdr = 6, 22
    canvas = Image.new("RGB", (len(indices) * (tw + pad) + pad, th + hdr + pad * 2), (12, 16, 24))
    draw = ImageDraw.Draw(canvas)
    for k, fi in enumerate(indices):
        fm = fi % L
        tag = "MORPH" if fm >= morph_start else "RAW"
        x = pad + k * (tw + pad)
        draw.text((x + 4, 3), f"f={fm:03d} ({tag})", fill=(140, 235, 225))
        canvas.paste(Image.fromarray(loop_frames[fm]).resize((tw, th), Image.Resampling.LANCZOS), (x, hdr + pad))
    canvas.save(path)


def cmd_probe(args):
    roi = parse_roi(args.roi)
    proxy, fps, W, H = decode_proxy(args.input)
    fps_f = float(fps)
    T = proxy.shape[0]
    head_min, tail_max, adjs, median_adj = detect_active_bounds(proxy, args.head_margin, args.tail_margin)
    odd_e, even_e = float(adjs[0::2].mean()), float(adjs[1::2].mean())
    on_twos = max(odd_e, even_e) / (min(odd_e, even_e) + 1e-6)

    print(f"=== PROBE: {args.input} ===")
    print(f"  Resolution: {W}x{H} | Frames: {T} ({T / fps_f:.2f}s @ {fps_f:.3f} fps)")
    print(f"  adj_MAD: median={median_adj:.2f}, min={adjs.min():.2f}, max={adjs.max():.2f} | on-twos={on_twos:.3f}")
    print(f"  Active non-braking range: [{head_min}..{tail_max}] ({(tail_max - head_min + 1) / fps_f:.2f}s)")
    print(f"  Max clean loop length (with K={args.morph_frames}): {(tail_max - head_min - args.morph_frames) / fps_f:.2f}s")

    cands, turning_points = search_best_loop_windows(
        proxy, fps_f, args.morph_frames, head_min, tail_max, args.min_sec, args.max_sec, roi=roi, top_n=args.top
    )
    if turning_points:
        dts = [turning_points[k + 1] - turning_points[k] for k in range(len(turning_points) - 1)]
        print(f"  ROI vertical turning points: {turning_points}")
        print(f"  Half-period intervals (frames): {dts}")

    print(f"\nTop {len(cands)} phase-locked K={args.morph_frames} candidates:")
    for idx, c in enumerate(cands, start=1):
        extra = f", v_corr={c['v_corr']:+.4f}, v_l1={c['v_l1']:.4f}" if roi else ""
        print(
            f"  #{idx}: head[{c['head_start']}..{c['head_start']+args.morph_frames-1}] "
            f"<-> tail[{c['tail_start']}..{c['tail_start']+args.morph_frames-1}] "
            f"=> L={c['loop_frames']}f ({c['loop_sec']:.2f}s) | "
            f"all_MAD={c['mad_all']:.2f}, vel_MAD={c['mad_vel']:.2f}{extra}"
        )


def cmd_auto_morph(args):
    import torch
    import torch.nn.functional as F
    from torchvision.models.optical_flow import Raft_Large_Weights, raft_large

    t0 = time.time()
    roi = parse_roi(args.roi)
    proxy, fps, W, H = decode_proxy(args.input)
    fps_f = float(fps)
    K = int(args.morph_frames)

    if args.head_start is not None and args.tail_start is not None:
        I_START = int(args.head_start)
        J_START = int(args.tail_start)
        L_LOOP = J_START - I_START
        chosen_meta = {"head_start": I_START, "tail_start": J_START, "loop_frames": L_LOOP, "loop_sec": L_LOOP / fps_f}
    else:
        head_min, tail_max, _, _ = detect_active_bounds(proxy, args.head_margin, args.tail_margin)
        cands, _ = search_best_loop_windows(
            proxy, fps_f, K, head_min, tail_max, args.min_sec, args.max_sec, roi=roi, top_n=1
        )
        chosen_meta = cands[0]
        I_START = chosen_meta["head_start"]
        J_START = chosen_meta["tail_start"]
        L_LOOP = chosen_meta["loop_frames"]

    print(f"=== AUTO-MORPH SELECTED ===")
    print(f"  head[{I_START}..{I_START+K-1}] <-> tail[{J_START}..{J_START+K-1}] | L={L_LOOP}f ({L_LOOP/fps_f:.3f}s)")
    if "v_corr" in chosen_meta and roi:
        print(f"  mad_all={chosen_meta['mad_all']:.2f}, v_corr={chosen_meta['v_corr']:+.4f}, v_l1={chosen_meta['v_l1']:.4f}")

    # Decode only the required full-resolution frame span [I_START .. J_START + K - 1]
    frames_full = {}
    container = av.open(args.input)
    for idx, frame in enumerate(container.decode(video=0)):
        if idx < I_START:
            continue
        if idx > J_START + K - 1:
            break
        frames_full[idx] = frame.to_ndarray(format="rgb24")
    container.close()
    print(f"Decoded {len(frames_full)} full-res {W}x{H} frames in {time.time() - t0:.1f}s")

    device = torch.device("cuda" if torch.cuda.is_available() and not args.cpu else "cpu")
    print(f"RAFT device: {device}")
    model = raft_large(weights=Raft_Large_Weights.DEFAULT, progress=False).to(device).eval()

    flow_w = max(64, int(round(args.flow_width / 8.0)) * 8)
    flow_h = max(64, int(round((flow_w * H / float(W)) / 8.0)) * 8)
    yy_g, xx_g = torch.meshgrid(
        torch.arange(H, device=device, dtype=torch.float32),
        torch.arange(W, device=device, dtype=torch.float32),
        indexing="ij",
    )

    def compute_flow(img1_u8, img2_u8):
        t1 = torch.from_numpy(img1_u8).permute(2, 0, 1).unsqueeze(0).float().to(device) / 127.5 - 1.0
        t2 = torch.from_numpy(img2_u8).permute(2, 0, 1).unsqueeze(0).float().to(device) / 127.5 - 1.0
        t1_s = F.interpolate(t1, size=(flow_h, flow_w), mode="bilinear", align_corners=False)
        t2_s = F.interpolate(t2, size=(flow_h, flow_w), mode="bilinear", align_corners=False)
        with torch.no_grad():
            flow_s = model(t1_s, t2_s)[-1]
        flow = F.interpolate(flow_s, size=(H, W), mode="bilinear", align_corners=False)
        flow[:, 0] *= W / float(flow_w)
        flow[:, 1] *= H / float(flow_h)
        return flow

    def sample_flow_at(flow, dx, dy):
        gx = 2.0 * (xx_g + dx) / (W - 1) - 1.0
        gy = 2.0 * (yy_g + dy) / (H - 1) - 1.0
        grid = torch.stack([gx, gy], dim=-1).unsqueeze(0)
        return F.grid_sample(flow, grid, mode="bilinear", padding_mode="border", align_corners=True)

    def warp_bicubic(img_u8, flow):
        img_t = torch.from_numpy(img_u8).permute(2, 0, 1).unsqueeze(0).float().to(device)
        gx = 2.0 * (xx_g + flow[0, 0]) / (W - 1) - 1.0
        gy = 2.0 * (yy_g + flow[0, 1]) / (H - 1) - 1.0
        grid = torch.stack([gx, gy], dim=-1).unsqueeze(0)
        return F.grid_sample(img_t, grid, mode="bicubic", padding_mode="border", align_corners=True).clamp(0.0, 255.0)

    def morph_pair(imgA, imgB, t):
        fAB = compute_flow(imgA, imgB)
        fBA = compute_flow(imgB, imgA)

        d0 = -t * fAB
        for _ in range(3):
            d0 = -t * sample_flow_at(fAB, d0[0, 0], d0[0, 1])
        d1 = -(1.0 - t) * fBA
        for _ in range(3):
            d1 = -(1.0 - t) * sample_flow_at(fBA, d1[0, 0], d1[0, 1])

        wA = warp_bicubic(imgA, d0)
        wB = warp_bicubic(imgB, d1)

        fbA = fAB + sample_flow_at(fBA, fAB[0, 0], fAB[0, 1])
        errA = torch.norm(sample_flow_at(fbA, d0[0, 0], d0[0, 1]), dim=1, keepdim=True)
        fbB = fBA + sample_flow_at(fAB, fBA[0, 0], fBA[0, 1])
        errB = torch.norm(sample_flow_at(fbB, d1[0, 0], d1[0, 1]), dim=1, keepdim=True)

        end_floor = 0.05 + 0.95 * ((2.0 * t - 1.0) ** 2)
        occA = end_floor + (1.0 - end_floor) * torch.exp(-errA / 6.0)
        occB = end_floor + (1.0 - end_floor) * torch.exp(-errB / 6.0)
        confA = occA * (1.0 - t)
        confB = occB * t
        out = (wA * confA + wB * confB) / (confA + confB + 1e-6)
        res = out[0].permute(1, 2, 0).clamp(0, 255).byte().cpu().numpy()

        del fAB, fBA, d0, d1, wA, wB, fbA, fbB, errA, errB, occA, occB, confA, confB, out
        if device.type == "cuda":
            torch.cuda.empty_cache()
        return res

    morph_frames = []
    for k in range(K):
        u = (k + 1.0) / float(K + 1)
        t = smootherstep(u)
        mf = morph_pair(frames_full[J_START + k], frames_full[I_START + k], t)
        morph_frames.append(mf)
        if k in (0, K // 2, K - 1):
            print(f"  morph {k + 1:2d}/{K} (t={t:.4f}) [{time.time() - t0:.1f}s]")

    # Zero-Wrap-Seam frame order: raw interior followed by morph back to native adjacent src[I_START + K]
    loop_frames = [frames_full[idx] for idx in range(I_START + K, J_START)] + morph_frames
    assert len(loop_frames) == L_LOOP

    out_audio = None
    audio_rate = 48000
    audio_layout = "stereo"
    if args.keep_audio:
        full_a, audio_rate, audio_layout = load_audio_resampled(args.input)
        if full_a is not None:
            s_start = int(round((I_START + K) / fps_f * audio_rate))
            target_samples = int(round(L_LOOP / fps_f * audio_rate))
            fade_samples = int(round(K / fps_f * audio_rate))
            seg = full_a[:, s_start : s_start + target_samples].copy()
            s_pre = int(round(I_START / fps_f * audio_rate))
            pre = full_a[:, s_pre : s_pre + fade_samples]
            if seg.shape[1] >= fade_samples and pre.shape[1] >= fade_samples:
                t_lin = np.linspace(0.0, 1.0, fade_samples, dtype=np.float32)
                seg[:, -fade_samples:] = (
                    seg[:, -fade_samples:] * np.cos(t_lin * (math.pi / 2.0))[None, :]
                    + pre[:, :fade_samples] * np.sin(t_lin * (math.pi / 2.0))[None, :]
                )
            out_audio = seg.astype(np.float32)

    os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
    encode_video(
        args.output,
        loop_frames,
        fps,
        W,
        H,
        crf=args.crf,
        codec=args.codec,
        audio=out_audio,
        audio_rate=audio_rate,
        audio_layout=audio_layout,
    )

    qc = compute_loop_qc(loop_frames, morph_k=K)
    if args.diag_dir:
        os.makedirs(args.diag_dir, exist_ok=True)
        km = K // 2
        crop_w = min(900, W // 2)
        crop_h = min(800, H // 2)
        if roi is not None:
            cx = int(W * 0.5 * (roi[0] + roi[2]))
            cy = int(H * 0.5 * (roi[1] + roi[3]))
        else:
            cx, cy = W // 2, H // 2
        x0 = max(0, min(W - crop_w, cx - crop_w // 2))
        y0 = max(0, min(H - crop_h, cy - crop_h // 2))
        save_triptych(
            frames_full[J_START + km],
            morph_frames[km],
            frames_full[I_START + km],
            (y0, y0 + crop_h, x0, x0 + crop_w),
            os.path.join(args.diag_dir, "mid_1to1_roi.png"),
            f"RAFT Morph Mid (t={smootherstep((km + 1.0) / (K + 1.0)):.2f})",
        )
        ex0 = max(0, W - crop_w)
        ey0 = max(0, (H - crop_h) // 2)
        save_triptych(
            frames_full[J_START + km],
            morph_frames[km],
            frames_full[I_START + km],
            (ey0, ey0 + crop_h, ex0, ex0 + crop_w),
            os.path.join(args.diag_dir, "mid_1to1_right_edge.png"),
            "RAFT Morph Mid | Right Border 1:1",
        )
        save_strip(
            loop_frames,
            [L_LOOP - 3, L_LOOP - 2, L_LOOP - 1, 0, 1, 2],
            L_LOOP - K,
            os.path.join(args.diag_dir, "wrap_6frame_strip.png"),
        )
        with open(os.path.join(args.diag_dir, "qc_report.json"), "w", encoding="utf-8") as fh:
            json.dump({"selection": chosen_meta, "qc": qc}, fh, indent=2)

    size_mb = os.path.getsize(args.output) / (1024.0 * 1024.0)
    print(f"\n=== AUTO-MORPH COMPLETE: {args.output} ===")
    print(f"  Frames: {L_LOOP} ({L_LOOP / fps_f:.3f}s @ {fps_f:.3f} fps) | Size: {size_mb:.2f} MB | Elapsed: {time.time() - t0:.1f}s")
    print(f"  Raw interior adj_MAD: mean={qc['raw_mean']:.2f}, p95={qc['raw_p95']:.2f}, max={qc['raw_max']:.2f}")
    print(f"  Morph zone   adj_MAD: mean={qc['morph_mean']:.2f}, max={qc['morph_max']:.2f}")
    print(f"  Wrap MAD: {qc['wrap_mad']:.2f} | Wrap |dRGB|: {qc['wrap_drgb']} | on-twos: {qc['on_twos']:.3f}")

    warnings = []
    if qc["morph_max"] > qc["raw_p95"] * 1.15:
        warnings.append(f"morph_max ({qc['morph_max']:.2f}) exceeds raw_p95 ({qc['raw_p95']:.2f})")
    if qc["on_twos"] >= 1.15:
        warnings.append(f"on-twos ({qc['on_twos']:.3f}) >= 1.15")
    if qc["wrap_drgb_max"] >= 0.5:
        warnings.append(f"wrap |dRGB| max ({qc['wrap_drgb_max']:.3f}) >= 0.5")
    print(f"  QC STATUS: {'PASS' if not warnings else 'WARN: ' + '; '.join(warnings)}")


def cmd_pad(args):
    pad_n = int(args.pad)
    container = av.open(args.input)
    fps = container.streams.video[0].average_rate
    W, H = container.streams.video[0].width, container.streams.video[0].height
    frames = [fr.to_ndarray(format="rgb24") for fr in container.decode(video=0)]
    container.close()
    if len(frames) <= pad_n:
        raise RuntimeError(f"Video length ({len(frames)}) must exceed --pad ({pad_n})")
    padded = frames[-pad_n:] + frames + frames[:pad_n]
    os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
    encode_video(args.output, padded, fps, W, H, crf=10 if args.crf is None else args.crf, codec=args.codec)
    print(f"Padded {len(frames)} -> {len(padded)} frames (+-{pad_n} cyclic wrap): {args.output}")


def cmd_unpad(args):
    pad_n = int(args.pad)
    container = av.open(args.input)
    fps = container.streams.video[0].average_rate
    W, H = container.streams.video[0].width, container.streams.video[0].height
    frames = [fr.to_ndarray(format="rgb24") for fr in container.decode(video=0)]
    container.close()
    if len(frames) <= 2 * pad_n + 4:
        raise RuntimeError(f"Video length ({len(frames)}) too short to strip +-{pad_n} frames")
    core = frames[pad_n : len(frames) - pad_n]
    os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
    encode_video(args.output, core, fps, W, H, crf=args.crf, codec=args.codec)
    qc = compute_loop_qc(core)
    print(f"Unpadded {len(frames)} -> {len(core)} frames: {args.output}")
    print(
        f"  adj_MAD: mean={qc['adj_mean']:.2f}, p95={qc['adj_p95']:.2f}, max={qc['adj_max']:.2f} | "
        f"wrap_MAD={qc['wrap_mad']:.2f} | wrap |dRGB|={qc['wrap_drgb']} | on-twos={qc['on_twos']:.3f}"
    )


def build_parser():
    parser = argparse.ArgumentParser(description="Seamless loop closing and cyclic VSR wrap-padding CLI for muse wallpapers.")
    sub = parser.add_subparsers(dest="command", required=True)

    p_probe = sub.add_parser("probe", help="Inspect braking zones, natural cycles, and top loop windows.")
    p_probe.add_argument("--input", required=True, help="Input video file path")
    p_probe.add_argument("--roi", default=None, help="Optional normalized subject ROI x0,y0,x1,y1")
    p_probe.add_argument("--min-sec", type=float, default=3.0, help="Minimum loop duration in seconds")
    p_probe.add_argument("--max-sec", type=float, default=12.0, help="Maximum loop duration in seconds")
    p_probe.add_argument("--morph-frames", type=int, default=24, help="Morph overlap length in frames")
    p_probe.add_argument("--head-margin", type=int, default=None, help="Override leading skip frames")
    p_probe.add_argument("--tail-margin", type=int, default=None, help="Override trailing last active frame index")
    p_probe.add_argument("--top", type=int, default=8, help="Number of distinct candidates to display")
    p_probe.set_defaults(func=cmd_probe)

    p_morph = sub.add_parser("auto-morph", help="Build phase-locked multi-frame RAFT bicubic seamless loop.")
    p_morph.add_argument("--input", required=True, help="Input video file path")
    p_morph.add_argument("--output", required=True, help="Output video path (.mp4 or .webm)")
    p_morph.add_argument("--roi", default=None, help="Optional normalized subject ROI x0,y0,x1,y1")
    p_morph.add_argument("--min-sec", type=float, default=3.0, help="Minimum loop duration in seconds")
    p_morph.add_argument("--max-sec", type=float, default=12.0, help="Maximum loop duration in seconds")
    p_morph.add_argument("--morph-frames", type=int, default=24, help="Morph overlap length in frames")
    p_morph.add_argument("--head-start", type=int, default=None, help="Optional manual head overlap start frame")
    p_morph.add_argument("--tail-start", type=int, default=None, help="Optional manual tail overlap start frame")
    p_morph.add_argument("--head-margin", type=int, default=None, help="Override leading skip frames")
    p_morph.add_argument("--tail-margin", type=int, default=None, help="Override trailing last active frame index")
    p_morph.add_argument("--flow-width", type=int, default=1440, help="RAFT optical flow working width")
    p_morph.add_argument("--crf", type=int, default=None, help="Encoder CRF (default 12 for H.264, 24 for VP9)")
    p_morph.add_argument("--codec", default=None, help="Override codec (libx264 or libvpx-vp9)")
    p_morph.add_argument("--keep-audio", action="store_true", help="Preserve and crossfade audio track (default muted)")
    p_morph.add_argument("--diag-dir", default=None, help="Optional directory for 1:1 QC crops and qc_report.json")
    p_morph.add_argument("--cpu", action="store_true", help="Force CPU execution")
    p_morph.set_defaults(func=cmd_auto_morph)

    p_pad = sub.add_parser("pad", help="Add cyclic wrap padding before temporal video upscaling.")
    p_pad.add_argument("--input", required=True, help="Input seamless loop video")
    p_pad.add_argument("--output", required=True, help="Output padded video")
    p_pad.add_argument("--pad", type=int, default=12, help="Frames to wrap-pad on each end")
    p_pad.add_argument("--crf", type=int, default=None, help="Encoder CRF (default 10)")
    p_pad.add_argument("--codec", default=None, help="Override codec")
    p_pad.set_defaults(func=cmd_pad)

    p_unpad = sub.add_parser("unpad", help="Strip cyclic wrap padding after temporal video upscaling and run QC.")
    p_unpad.add_argument("--input", required=True, help="Input upscaled padded video")
    p_unpad.add_argument("--output", required=True, help="Output final seamless video")
    p_unpad.add_argument("--pad", type=int, default=12, help="Frames to strip from each end")
    p_unpad.add_argument("--crf", type=int, default=None, help="Encoder CRF")
    p_unpad.add_argument("--codec", default=None, help="Override codec")
    p_unpad.set_defaults(func=cmd_unpad)

    return parser


def main():
    parser = build_parser()
    args = parser.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
