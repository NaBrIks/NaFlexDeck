# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Oleg Kozhevnikov
"""Run the native OBS state test against a deterministic loopback OBS peer.

Requires websockets==15.0.1. Pass naflexdeck_obs_state_test.exe as the argument.
"""
import asyncio
import base64
import hashlib
import json
import math
import sys
from websockets.asyncio.server import serve
from websockets.exceptions import ConnectionClosed


def hash64(value):
    return base64.b64encode(hashlib.sha256(value.encode()).digest()).decode()


async def main():
    connections = 0
    starts = 0
    recording = False
    name = "Audio input"
    gain = 0
    gain_mul = 1
    gains = []
    subscriptions = []
    window_enabled = False
    camera_name = "Camera"
    camera_levels = [[0, 0, 0]]
    camera_muted = False
    plugin_levels = [[0, 0, 0]]
    latch_armed = False
    latch_refreshes = 0
    latch_skip_refresh = False
    latch_reset_sent = False
    invalid_contract = None
    active = {"Audio input": True, "Camera": False, "Enabled capture": True, "Third-party audio": False}
    showing = {"Audio input": True, "Camera": True, "Enabled capture": True, "Third-party audio": False}
    inputs = [
        {"inputName": name, "inputUuid": "audio-id", "inputKind": "wasapi_input_capture", "inputKindCaps": 130},
        {"inputName": "Video only", "inputUuid": "video-id", "inputKind": "monitor_capture", "inputKindCaps": 1},
        {"inputName": "Disabled window", "inputUuid": "window-id", "inputKind": "window_capture", "inputKindCaps": 3},
        {"inputName": "Camera", "inputUuid": "camera-id", "inputKind": "dshow_input", "inputKindCaps": 135},
        {"inputName": "Disabled game", "inputUuid": "game-id", "inputKind": "game_capture", "inputKindCaps": 3},
        {"inputName": "Enabled capture", "inputUuid": "enabled-id", "inputKind": "window_capture", "inputKindCaps": 3},
        {"inputName": "Third-party audio", "inputUuid": "plugin-id", "inputKind": "third_party", "inputKindCaps": 2},
    ]
    for input in inputs:
        input["unversionedInputKind"] = input["inputKind"]
    page_events = [
        ("Console", True, -100, 0),
        ("Audio", True, -100, 0.00001),
        ("Fonts", False, 6, 10 ** 0.3),
        ("Console", True, 6, 10 ** 0.3),
        ("Details", False, 0, 1),
        ("Audio", True, -14, 10 ** -0.7),
        ("Details", False, -14, 10 ** -0.7),
        ("Audio", True, -14, 10 ** -0.7),
    ]

    async def peer(socket):
        nonlocal connections, starts, recording, gain, gain_mul, window_enabled
        nonlocal camera_name, camera_levels, camera_muted, plugin_levels
        nonlocal latch_armed, latch_refreshes, latch_skip_refresh, latch_reset_sent
        connections += 1
        if connections > 1:
            await asyncio.sleep(0.4)
        hello = json.dumps({"op": 0, "d": {"rpcVersion": 1, "authentication": {
            "salt": "test-salt", "challenge": "test-challenge"}}})

        async def fragments():
            yield hello[:12]
            await asyncio.sleep(0.15)
            yield hello[12:]

        await socket.send(fragments())
        identify = json.loads(await socket.recv())
        expected = hash64(hash64("test-password" + "test-salt") + "test-challenge")
        assert identify["op"] == 1 and identify["d"]["authentication"] == expected
        assert identify["d"]["eventSubscriptions"] & (1 << 16)
        assert identify["d"]["eventSubscriptions"] & (1 << 17)
        assert identify["d"]["eventSubscriptions"] & (1 << 18)
        meter_enabled = True
        await socket.send(json.dumps({"op": 2, "d": {"negotiatedRpcVersion": 1}}))

        async def event(kind, data):
            if invalid_contract == ("event", kind):
                data = dict(data)
                if kind == "InputVolumeMeters":
                    data["inputs"] = [dict(input) for input in data["inputs"]]
                    data["inputs"][0].pop("inputUuid")
                else:
                    data.pop("inputUuid")
            await socket.send(json.dumps({"op": 5, "d": {"eventType": kind, "eventData": data}}))

        if invalid_contract == ("event", "InputVolumeChanged"):
            await event("InputVolumeChanged", {"inputName": name, "inputUuid": "audio-id",
                                              "inputVolumeDb": gain, "inputVolumeMul": gain_mul})

        async def meters():
            count = 0
            try:
                while True:
                    if meter_enabled:
                        count += 1
                        peak = 0.8 if count == 4 else 0.2
                        await event("InputVolumeMeters", {"inputs": [
                            {"inputName": name, "inputUuid": "audio-id",
                             "inputLevelsMul": [[0.01, peak, max(peak, 0.3)], [0.01, 0.1, 0.2]]},
                            {"inputName": "Disabled window", "inputUuid": "window-id", "inputLevelsMul": []},
                            {"inputName": camera_name, "inputUuid": "camera-id", "inputLevelsMul": camera_levels},
                            {"inputName": "Enabled capture", "inputUuid": "enabled-id",
                             "inputLevelsMul": [["not a number", 0, 0], []]},
                            {"inputName": "Third-party audio", "inputUuid": inputs[6]["inputUuid"],
                             "inputLevelsMul": plugin_levels}]})
                    await asyncio.sleep(0.05)
            except ConnectionClosed:
                pass

        meter_task = asyncio.create_task(meters())
        try:
            async for packet in socket:
                request = json.loads(packet)
                if request["op"] == 3:
                    index = len(subscriptions)
                    assert index < len(page_events), "unexpected page subscription change"
                    page, enabled, gain, gain_mul = page_events[index]
                    mask = request["d"]["eventSubscriptions"]
                    meter_enabled = bool(mask & (1 << 16))
                    assert meter_enabled == enabled, (page, mask)
                    assert mask & 8, "ordinary input events must remain subscribed"
                    assert mask & (1 << 17) and mask & (1 << 18), "source state subscriptions must remain enabled"
                    subscriptions.append((page, meter_enabled))
                    await event("InputVolumeChanged", {"inputName": name, "inputUuid": "audio-id",
                        "inputVolumeDb": gain, "inputVolumeMul": gain_mul})
                    if index in (0, 1):
                        active["Camera"] = index == 0
                        showing["Camera"] = index == 1
                        # UUID is authoritative even if an event carries an older name.
                        await event("InputActiveStateChanged", {"inputName": "Old camera name",
                            "inputUuid": "camera-id", "videoActive": active["Camera"]})
                        await event("InputShowStateChanged", {"inputName": "Camera",
                            "inputUuid": "camera-id", "videoShowing": showing["Camera"]})
                    if index in (3, 4):
                        window_enabled = page == "Console"
                        await event("InputSettingsChanged", {"inputName": "Disabled window",
                            "inputUuid": "window-id", "inputSettings": {"capture_audio": window_enabled}})
                    if index == 5:
                        camera_levels = []
                        plugin_levels = []
                        camera_muted = True
                        await event("InputMuteStateChanged", {"inputName": camera_name,
                            "inputUuid": "camera-id", "inputMuted": True})
                    if index == 6:
                        latch_armed = True
                    if index == 7:
                        camera_levels = [[0, 0, 0]]
                    continue
                data = request["d"]
                kind = data["requestType"]
                args = data.get("requestData", {})
                target = args.get("inputName", args.get("sourceName", ""))
                status = {"result": True, "code": 100}
                if kind == "GetVersion" and latch_armed:
                    if latch_skip_refresh:
                        latch_skip_refresh = False
                    else:
                        latch_refreshes += 1
                    assert 1 <= latch_refreshes <= 4, latch_refreshes
                    if latch_refreshes == 2:
                        camera_name = "Renamed camera"
                        inputs[3]["inputName"] = camera_name
                        inputs[6]["inputUuid"] = "replacement-plugin-id"
                    if latch_refreshes == 4:
                        camera_levels = []
                if (kind == "GetInputMute" and target == camera_name and
                        latch_refreshes == 3 and not latch_reset_sent):
                    # Reset arrives in the middle of a snapshot, after GetInputList.
                    latch_reset_sent = True
                    latch_skip_refresh = True
                    await event("InputSettingsChanged", {"inputName": "Stale camera name",
                        "inputUuid": "camera-id", "inputSettings": {"device": "changed"}})
                if kind == "StartRecord":
                    latch_armed = False
                    starts += 1
                    assert starts == 1, "a start was replayed after reconnect"
                    recording = True
                    await event("RecordStateChanged", {"outputState": "OBS_WEBSOCKET_OUTPUT_STARTING"})
                    await socket.close()
                    return
                if kind == "SetInputVolume":
                    assert args["inputName"] == name
                    has_db, has_mul = "inputVolumeDb" in args, "inputVolumeMul" in args
                    assert has_db != has_mul, "exactly one volume representation is required"
                    requested = args["inputVolumeDb"] if has_db else args["inputVolumeMul"]
                    gains.append(("db" if has_db else "mul", requested))
                    if has_db and requested == -12:
                        status = {"result": False, "code": 402, "comment": "Simulated range rejection"}
                    else:
                        await asyncio.sleep(0.2)
                        gain_mul = 10 ** (requested / 20) if has_db else requested
                        gain = requested if has_db else 20 * math.log10(gain_mul) if gain_mul else -100
                if kind == "StopRecord":
                    recording = False
                    await event("RecordStateChanged", {"outputState": "OBS_WEBSOCKET_OUTPUT_STOPPED",
                                                       "outputPath": "test-recording.mkv"})
                if kind in ("GetInputVolume", "GetInputMute"):
                    assert target != "Video only", "known video-only sources must not be probed as audio"
                    assert target != "Disabled game", "explicitly disabled built-in audio must be excluded"
                    assert target != "Disabled window" or window_enabled, "default-disabled audio must be excluded"
                settings = {"capture_audio": window_enabled} if target == "Disabled window" and window_enabled else {}
                if target == "Disabled game":
                    settings = {"capture_audio": False}
                if target == "Enabled capture":
                    settings = {"capture_audio": True}
                if kind == "GetInputDefaultSettings":
                    assert args["inputKind"] == "window_capture", "explicit values must override defaults"
                if kind == "GetSourceActive" and target == "Third-party audio":
                    status = {"result": False, "code": 600, "comment": "Simulated unavailable source activity"}
                responses = {
                    "GetVersion": {"obsVersion": f"latch-{latch_refreshes}" if latch_armed else "test",
                                   "availableRequests": ["PauseRecord", "ResumeRecord"]},
                    "GetStreamStatus": {"outputActive": False},
                    "GetRecordStatus": {"outputActive": recording, "outputPaused": False, "outputDuration": 1000},
                    "GetStudioModeEnabled": {"studioModeEnabled": False},
                    "GetSceneList": {"currentProgramSceneName": "Scene", "currentPreviewSceneName": None,
                                     "scenes": [{"sceneName": "Scene"}]},
                    "GetInputList": {"inputs": inputs},
                    "GetInputSettings": {"inputSettings": settings},
                    "GetInputDefaultSettings": {"defaultInputSettings": {}},
                    "GetSourceActive": {"videoActive": active.get("Camera" if target == camera_name else target, True),
                                        "videoShowing": showing.get("Camera" if target == camera_name else target, True)},
                    "GetInputVolume": {"inputVolumeDb": gain if target == name else 0,
                                       "inputVolumeMul": gain_mul if target == name else 1},
                    "GetInputMute": {"inputMuted": camera_muted if target == camera_name else False},
                    "StopRecord": {"outputPath": "test-recording.mkv"},
                    "SetInputVolume": {},
                }
                if kind == "GetInputList" and invalid_contract and invalid_contract[0] == "metadata":
                    _, field, value = invalid_contract
                    malformed = [dict(input) for input in inputs]
                    if value is None:
                        malformed[0].pop(field)
                    else:
                        malformed[0][field] = value
                    responses[kind] = {"inputs": malformed}
                assert kind in responses, kind
                await socket.send(json.dumps({"op": 7, "d": {"requestType": kind,
                    "requestId": data["requestId"], "requestStatus": status, "responseData": responses[kind]}}))
        except ConnectionClosed:
            pass
        finally:
            meter_task.cancel()
            await asyncio.gather(meter_task, return_exceptions=True)

    async with serve(peer, "127.0.0.1", 0, subprotocols=["obswebsocket.json"]) as server:
        port = server.sockets[0].getsockname()[1]
        process = await asyncio.create_subprocess_exec(sys.argv[1], str(port))
        result = await process.wait()
        if result:
            return result
        for invalid_contract in (
            ("metadata", "inputName", ""),
            ("metadata", "inputUuid", None),
            ("metadata", "inputKind", ""),
            ("metadata", "unversionedInputKind", None),
            ("metadata", "inputKindCaps", None),
            ("metadata", "inputKindCaps", -1),
            ("metadata", "inputKindCaps", 1 << 32),
            ("metadata", "inputKindCaps", "130"),
            ("event", "InputVolumeChanged"),
            ("event", "InputVolumeMeters"),
        ):
            process = await asyncio.create_subprocess_exec(sys.argv[1], str(port), "--invalid-contract")
            result = await process.wait()
            if result:
                return result
        invalid_contract = None
    assert starts == 1 and connections >= 2
    assert gains == [("db", -12), ("db", -6), ("db", -14), ("db", -100), ("mul", 0), ("db", 6),
                     ("db", -4), ("mul", 0), ("db", -2), ("db", -100)], gains
    assert subscriptions == [(page, enabled) for page, enabled, _, _ in page_events], subscriptions
    assert latch_refreshes == 4 and latch_reset_sent and not latch_skip_refresh
    print("PASS loopback wire forms, gain coalescing, audio-page subscriptions, and source-channel evidence", flush=True)
    print("PASS required input metadata and event UUID contracts reject malformed peers", flush=True)
    return result


if __name__ == "__main__":
    sys.exit(asyncio.run(main()))
