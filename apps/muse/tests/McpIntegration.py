import argparse
import asyncio
import base64
import copy
import hashlib
import importlib.metadata
import json
import os
from pathlib import Path
import subprocess
import time
import uuid

import httpx
from mcp import ClientSession
from mcp.client.streamable_http import streamable_http_client


async def verify(executable, audio, output):
    output.mkdir(parents=True, exist_ok=True)
    data = output / ("data-" + uuid.uuid4().hex)
    data.mkdir()
    report = {"sdk": importlib.metadata.version("mcp"), "executable": str(executable),
              "executableSha256": hashlib.sha256(executable.read_bytes()).hexdigest(),
              "dataDirectory": str(data), "calls": [], "checks": []}
    process_log = (output / "host.log").open("w", encoding="utf-8")
    process = subprocess.Popen([str(executable), "--preview", "--audio-file", str(audio),
                               "--data-dir", str(data), "--quit-after", "45000",
                               "--report", str(output / "host-report.json")],
                              stdout=process_log, stderr=process_log,
                              creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0)

    def check(ok, label):
        report["checks"].append({"name": label, "passed": bool(ok)})
        print(("PASS " if ok else "FAIL ") + label, flush=True)
        if not ok:
            raise AssertionError(label)

    try:
        deadline = time.monotonic() + 15
        while not (data / "mcp.json").exists():
            if time.monotonic() > deadline or process.poll() is not None:
                raise RuntimeError("Host did not publish MCP discovery")
            await asyncio.sleep(0.1)
        connection = json.loads((data / "mcp.json").read_text(encoding="utf-8"))
        async with httpx.AsyncClient(headers={"Authorization": "Bearer " + connection["token"]},
                                     timeout=15, trust_env=False) as http:
            async with streamable_http_client(connection["url"], http_client=http) as (reader, writer, _):
                async with ClientSession(reader, writer) as session:
                    initialized = await session.initialize()
                    check(initialized.serverInfo.name == "muse", "official SDK initialized running muse")
                    tools = await session.list_tools()
                    check(len(tools.tools) == 10, "ten typed MCP tools discovered")
                    resources = await session.list_resources()
                    check(len(resources.resources) == 3, "three authoring resources discovered")
                    docs = await session.read_resource("muse://docs/wallpaper")
                    check("Web Bridge v1" in docs.contents[0].text, "bundled package protocol readable over MCP")

                    async def call(name, arguments=None, expect_error=False):
                        arguments = arguments or {}
                        result = await session.call_tool(name, arguments)
                        record = {"name": name, "arguments": copy.deepcopy(arguments),
                                  "result": result.model_dump(mode="json", exclude_none=True)}
                        for item in record["result"].get("content", []):
                            if item.get("type") == "image":
                                item["data"] = "<saved separately as PNG>"
                        report["calls"].append(record)
                        if expect_error:
                            check(result.isError, name + " rejected invalid operation")
                        elif result.isError:
                            raise RuntimeError(str(result.content))
                        return result

                    async def ready(package_id=None):
                        deadline = time.monotonic() + 15
                        while True:
                            state = (await call("muse_get_state")).structuredContent
                            wall = state["wallpaper"]
                            if wall["ready"] and wall["page"]["loaded"] and (package_id is None or wall["id"] == package_id):
                                return state
                            if time.monotonic() > deadline:
                                raise RuntimeError("Wallpaper readiness timed out")
                            await asyncio.sleep(0.1)

                    baseline = await ready()
                    await call("muse_list_packages")
                    original_id = baseline["wallpaper"]["id"]
                    template = await session.read_resource("muse://templates/wallpaper")
                    package = json.loads(template.contents[0].text)
                    manifest = json.loads(package["files"][0]["text"])
                    package_id = "io.muse.mcp-integration"
                    manifest["id"] = package_id
                    manifest["name"] = "MCP integration wallpaper"
                    manifest["settings"] += [
                        {"key": "gain", "label": "Gain", "type": "number", "default": 1, "min": 0, "max": 4, "step": 0.1},
                        {"key": "analysisPeakWidth", "label": "Peak width", "type": "number", "default": 1, "min": 0.25, "max": 12, "step": 0.25},
                    ]
                    package["files"][0]["text"] = json.dumps(manifest)
                    html = package["files"][1]["text"]
                    html = html.replace("ctx.fillStyle=color;", "ctx.fillStyle=color;ctx.fillRect(40,40,80,80);")
                    package["files"][1]["text"] = html.replace("draw();\n</script>", "draw();console.error('mcp-error-probe');\n</script>")
                    validate = await call("muse_install_package", {**package, "validateOnly": True})
                    check(not validate.structuredContent["installed"], "validateOnly did not install")
                    installed = await call("muse_install_package", package)
                    check(installed.structuredContent["installed"], "package created without restart")
                    await call("muse_apply_wallpaper", {"id": package_id})
                    state = await ready(package_id)
                    check(any("mcp-error-probe" in e["message"] for e in state["wallpaper"]["page"]["errors"]), "actual JavaScript errors exposed")
                    first_generation = state["wallpaper"]["generation"]
                    await call("muse_get_package", {"kind": "wallpaper", "id": package_id})
                    await call("muse_set_settings", {"kind": "wallpaper", "id": package_id,
                                                   "values": {"accentColor": "#FF3355", "gain": 1.5, "analysisPeakWidth": 3}})
                    await asyncio.sleep(0.3)
                    state = (await call("muse_get_state")).structuredContent
                    check(state["wallpaper"]["settings"]["accentColor"] == "#FF3355" and state["audio"]["peakWidth"] == 3,
                          "parameter patch reaches settings and real Analysis Engine")
                    await call("muse_set_settings", {"kind": "wallpaper", "id": package_id,
                                                   "values": {"gain": 2, "unknown": 3}}, expect_error=True)
                    state = (await call("muse_get_state")).structuredContent
                    check(state["wallpaper"]["settings"]["gain"] == 1.5, "invalid multi-value patch is atomic")
                    stored = json.loads((data / "settings.json").read_text(encoding="utf-8"))
                    check(stored["values"][package_id]["gain"] == 1.5, "MCP settings persisted to same host StateStore")
                    await call("muse_reload_packages")
                    state = await ready(package_id)
                    check(state["wallpaper"]["generation"] > first_generation and state["wallpaper"]["settings"]["gain"] == 1.5,
                          "reload preserves selection and settings, advances generation")
                    frame_a = state["audioFrame"]
                    await asyncio.sleep(0.3)
                    frame_b = (await call("muse_get_state")).structuredContent["audioFrame"]
                    check(frame_a and frame_b and frame_a["timeSeconds"] != frame_b["timeSeconds"] and max(frame_b["bands"]) > 0,
                          "real fixture audio advances with nonzero spectrum")
                    package["files"][1]["text"] = html.replace("#101722", "#102030")
                    replaced = await call("muse_install_package", {**package, "replace": True})
                    backup = Path(replaced.structuredContent["backup"])
                    check(backup.is_dir() and (backup / "index.html").read_text(encoding="utf-8") != package["files"][1]["text"],
                          "replacement keeps prior package backup")
                    state = await ready(package_id)
                    check(not state["wallpaper"]["page"]["errors"], "updated generation has no JavaScript errors")
                    readback = await call("muse_read_package_file", {"kind": "wallpaper", "id": package_id, "path": "index.html"})
                    check(readback.structuredContent["sha256"] == hashlib.sha256(package["files"][1]["text"].encode()).hexdigest(),
                          "installed file SHA256 matches submitted source")
                    await call("muse_read_package_file", {"kind": "wallpaper", "id": package_id, "path": "../settings.json"}, expect_error=True)
                    invalid = copy.deepcopy(package)
                    invalid["files"][0]["text"] = "{}"
                    await call("muse_install_package", {**invalid, "replace": True}, expect_error=True)
                    check((await ready(package_id))["wallpaper"]["settings"]["gain"] == 1.5, "failed replacement leaves active wallpaper intact")
                    builtin = copy.deepcopy(package)
                    builtin_manifest = {**manifest, "id": original_id}
                    builtin["files"][0]["text"] = json.dumps(builtin_manifest)
                    await call("muse_install_package", {**builtin, "replace": True}, expect_error=True)
                    builtin["files"][0]["path"] = "WALLPAPER.JSON"
                    await call("muse_install_package", {**builtin, "replace": True}, expect_error=True)
                    screenshot = await call("muse_capture", {"target": "wallpaper"})
                    image = next(c for c in screenshot.content if c.type == "image")
                    image_bytes = base64.b64decode(image.data)
                    (output / "wallpaper.png").write_bytes(image_bytes)
                    check(image_bytes.startswith(b"\x89PNG\r\n\x1a\n"), "captured actual rendered wallpaper PNG")
                    report["capture"] = {**screenshot.structuredContent, "path": str(output / "wallpaper.png"),
                                         "sha256": hashlib.sha256(image_bytes).hexdigest()}
                    delivered = output / "wallpaper-package"
                    delivered.mkdir(exist_ok=True)
                    for file in package["files"]:
                        (delivered / file["path"]).write_text(file["text"], encoding="utf-8")
                    restore = copy.deepcopy(package)
                    restored_manifest = {**manifest, "id": "io.muse.mcp-restore-check"}
                    restore["files"][0]["text"] = json.dumps(restored_manifest)
                    restore["files"][1]["text"] = (backup / "index.html").read_text(encoding="utf-8")
                    await call("muse_install_package", restore)
                    restored = await call("muse_read_package_file", {"kind": "wallpaper", "id": restored_manifest["id"], "path": "index.html"})
                    check(restored.structuredContent["sha256"] == hashlib.sha256((backup / "index.html").read_bytes()).hexdigest(),
                          "backup restoration verified on additional package copy")
                    widget_manifest = {**manifest, "id": "io.muse.mcp-widget-check", "size": {"width": 300, "height": 160}, "media": False}
                    widget = copy.deepcopy(package)
                    widget["kind"] = "widget"
                    widget["files"][0] = {"path": "widget.json", "text": json.dumps(widget_manifest)}
                    await call("muse_install_package", widget)
                    await call("muse_set_widget", {"id": widget_manifest["id"], "enabled": True})
                    deadline = time.monotonic() + 10
                    while True:
                        state = (await call("muse_get_state")).structuredContent
                        if any(w["id"] == widget_manifest["id"] and w["ready"] for w in state["widgets"]):
                            break
                        if time.monotonic() > deadline:
                            raise RuntimeError("Widget readiness timed out")
                        await asyncio.sleep(0.1)
                    check(True, "MCP-created widget enabled in real host")
                    await call("muse_set_widget", {"id": widget_manifest["id"], "enabled": False})
                    await call("muse_apply_wallpaper", {"id": original_id})
                    state = await ready(original_id)
                    check(not state["widgets"], "initial wallpaper and widget state restored")
                    report["finalState"] = state
        report["passed"] = True
    finally:
        try:
            report["exitCode"] = await asyncio.to_thread(process.wait, timeout=55)
        except subprocess.TimeoutExpired:
            process.terminate()
            report["exitCode"] = process.wait(timeout=5)
        process_log.close()
        report["discoveryRemovedOnExit"] = not (data / "mcp.json").exists()
        (output / "integration-report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path)
    parser.add_argument("audio", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    asyncio.run(verify(args.executable.resolve(), args.audio.resolve(), args.output.resolve()))
