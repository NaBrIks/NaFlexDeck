# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Oleg Kozhevnikov
"""Authenticated panel diagnostics and explicit live control test.

Requires websockets==15.0.1 and cbor2==5.6.5. The token is read from
NAFLEXDECK_TOKEN. --exercise changes a free OBS and restores scene/mute/gain.
"""
import argparse
import asyncio
import json
import math
import os
from pathlib import Path
import struct
import time
import cbor2
from websockets.asyncio.client import connect


async def main(args):
    output = Path(args.output)
    output.mkdir(parents=True, exist_ok=True)
    token = os.environ.get("NAFLEXDECK_TOKEN", "")
    headers = {"Authorization": "Bearer " + token} if token else {}
    async with connect(f"ws://{args.address}:{args.port}/ws", additional_headers=headers,
                       max_size=32768, open_timeout=5) as socket:
        assert cbor2.loads(await socket.recv()) == [1, 0, "NaFlexDeck"]

        async def call(command, required=True):
            await socket.send(cbor2.dumps([1, 8, command]))
            async with asyncio.timeout(10):
                while True:
                    packet = cbor2.loads(await socket.recv())
                    if packet[1] == 9:
                        result = packet[2]
                        if required and not result["ok"]:
                            raise RuntimeError(result["error"])
                        return result
                    if packet[1] == 5:
                        raise RuntimeError(packet[2])

        async def wait(condition, timeout=15):
            end = time.monotonic() + timeout
            while time.monotonic() < end:
                state = await call("snapshot")
                if condition(state):
                    return state
                await asyncio.sleep(0.1)
            raise RuntimeError("Panel state confirmation timed out")

        async def capture(name):
            await call("capture")
            raw = bytearray()
            async with asyncio.timeout(15):
                while True:
                    await socket.send(cbor2.dumps([1, 8, f"capture-next:{len(raw)}"]))
                    packet = cbor2.loads(await socket.recv())
                    assert packet[0:2] == [1, 10], "unexpected capture reply"
                    offset, total, width, height, stride, pixels = packet[2]
                    assert offset == len(raw) and total <= 4 * 1024 * 1024
                    raw.extend(pixels)
                    if len(raw) == total:
                        break
            assert stride >= width * 2 and len(raw) >= stride * height
            rgb = bytearray()
            for row in range(height):
                for value, in struct.iter_unpack("<H", raw[row * stride: row * stride + width * 2]):
                    rgb.extend(((value >> 11) * 255 // 31, ((value >> 5) & 63) * 255 // 63,
                                (value & 31) * 255 // 31))
            (output / f"{name}.ppm").write_bytes(f"P6\n{width} {height}\n255\n".encode() + rgb)
            print(f"PASS LVGL capture {name} {width}x{height}", flush=True)

        original = await wait(lambda state: state["ready"])
        (output / "before.json").write_text(json.dumps(original, ensure_ascii=False, indent=2), encoding="utf-8")
        print(f"PASS live panel snapshot scenes={len(original['scenes'])} inputs={len(original['inputs'])}", flush=True)
        for command in ("record", "scenes", "audio2", "mixer", "meters"):
            rejected = await call(command, required=False)
            assert not rejected["ok"], f"obsolete page command was accepted: {command}"
        print("PASS obsolete page commands are rejected", flush=True)
        for page in ("console", "audio", "details", "fonts"):
            await call(page)
            if page == "audio":
                await wait(lambda state: state["meters"] >= original["meters"] + 4)
            await asyncio.sleep(0.3)
            await capture(page)
        if not args.exercise:
            return
        if original["record"] != 1 or original["streaming"]:
            raise RuntimeError("OBS is in use; exercise requires stopped recording and stream")
        restore_target = original["preview"] if original["studio"] else original["program"]
        restore_scene = original["scenes"].index(restore_target)
        if restore_scene >= 9:
            raise RuntimeError("The original scene is outside the nine direct controls; exercise cannot restore it")
        started = False
        input_before = original["inputs"][0] if original["inputs"] else None
        alternative = next((i for i, name in enumerate(original["scenes"][:4])
                            if name != (original["preview"] if original["studio"] else original["program"])), None)
        try:
            await call("console")
            await call("start")
            started = True
            await wait(lambda state: state["record"] == 2 and not state["busy"])
            await capture("record-active")
            await call("pause")
            await wait(lambda state: state["record"] == 3 and not state["busy"])
            await call("resume")
            await wait(lambda state: state["record"] == 2 and not state["busy"])
            first = await call("stop")
            assert first["record"] == 2
            await capture("record-confirm")
            # A hardware capture can outlast the confirmation window. Reset
            # the arm explicitly, then issue the two presses without a capture.
            await call("console")
            await call("stop")
            await call("stop")
            completed = await wait(lambda state: state["record"] == 1 and not state["busy"])
            assert completed["path"], "OBS did not return a file path"
            print("PASS panel Start/Pause/Resume/confirmed Stop and output path", flush=True)
            await capture("record-complete")
            if alternative is not None:
                await call("console")
                await call(f"scene{alternative}")
                await wait(lambda state: (state["preview"] if state["studio"] else state["program"]) ==
                           original["scenes"][alternative] and not state["busy"])
                print("PASS panel scene button", flush=True)
            if input_before is not None:
                await call("audio")
                await call("mute0")
                await wait(lambda state: state["inputs"][0]["muted"] != input_before["muted"] and not state["busy"])
                gain = max(-99, math.floor(input_before["gain"]) - 3)
                await call(f"gain:0:{gain}")
                await wait(lambda state: abs(state["inputs"][0]["gain"] - gain) < 0.1 and not state["busy"])
                print("PASS panel mute and gain", flush=True)
        finally:
            state = await wait(lambda current: current["ready"] and not current["busy"])
            if started and state["record"] != 1:
                await call("console")
                await call("stop")
                await call("stop")
                await wait(lambda current: current["record"] == 1 and not current["busy"])
            await call("console")
            await call(f"scene{restore_scene}")
            await wait(lambda current: (current["preview"] if current["studio"] else current["program"]) == restore_target
                       and not current["busy"])
            if input_before is not None:
                await call("audio")
                current = await call("snapshot")
                if current["inputs"][0]["muted"] != input_before["muted"]:
                    await call("mute0")
                    await wait(lambda current: not current["busy"])
                await call(f"gain:0:{input_before['gain']}")
                await wait(lambda current: not current["busy"])
            final = await call("snapshot")
            (output / "after.json").write_text(json.dumps(final, ensure_ascii=False, indent=2), encoding="utf-8")
            assert final["record"] == original["record"] and final["streaming"] == original["streaming"]
            assert final["program"] == original["program"] and final["preview"] == original["preview"]
            for before, after in zip(original["inputs"], final["inputs"], strict=True):
                assert before["name"] == after["name"] and before["muted"] == after["muted"]
                assert abs(before["gain"] - after["gain"]) < 0.1
            await call("console")
            print("PASS original OBS scene, mute, gain, record and stream state restored", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--address", required=True)
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--output", default="../local/builds/NaFlexDeck/panel-check")
    parser.add_argument("--exercise", action="store_true")
    asyncio.run(main(parser.parse_args()))
