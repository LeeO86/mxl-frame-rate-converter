#!/usr/bin/env python3
"""IS-05 on the sender: master_enable false stops writing the flow and removes it, true writes it again.

usage: sender_enable.py <mxl-frame-rate-converter>

After every step IS-05 (active and staged), IS-04, the status, the metric and the disk must say the same, and the
converter stays ready. Three converters run, all without a GPU: one is the source, the one under test follows it,
and the source and a third one read its output. Also: null and foreign ids, a restart while off, a killed process,
an output directory with another domain id. RATE and HISTORY_NS set the size of the output flow.
"""

import http.client
import json
import os
import signal
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

BIN = sys.argv[1]
WEB = int(os.environ.get("SENDER_WEB_PORT", "18290"))
SOURCE, READER = WEB + 10, WEB + 20
NMOS = 1000  # NMOS port = web port + this
RATE, HISTORY = os.environ.get("RATE", "25"), os.environ.get("HISTORY_NS", "200000000")
work = tempfile.mkdtemp(prefix="frc-sender-")
root = work + "/mxl"
os.mkdir(root)
output = f"{root}/{WEB}"
ACTIVE = {"activation": {"mode": "activate_immediate"}}
failed = []


def call(path, port=WEB, method="GET", body=None):
    request = urllib.request.Request(f"http://127.0.0.1:{port}{path}", method=method, headers={"Content-Type": "application/json"},
                                     data=None if body is None else json.dumps(body).encode())
    try:
        with urllib.request.build_opener(urllib.request.ProxyHandler({})).open(request, timeout=5) as reply:
            return reply.status, reply.read()
    except urllib.error.HTTPError as error:
        return error.code, error.read()
    except OSError:
        return 0, b"{}"


def get(path, port=WEB):
    return json.loads(call(path, port)[1])


def status(part, port=WEB):
    return get("/api/v1/status", port)[part]


def wait_for(check, seconds):
    start = time.monotonic()
    while time.monotonic() - start < seconds:
        if check():
            return time.monotonic() - start
        time.sleep(0.02)
    return None


def expect(what, ok, detail=""):
    print(("ok      " if ok else "FAILED  ") + what + ("" if ok else f": {detail}"), flush=True)
    if not ok:
        failed.append(what)


def environment(port, **more):
    return {**os.environ, "MXL_DOMAIN_SCAN_PATH": root, "MXL_OUTPUT_DOMAIN_DIR": f"{root}/{port}", "FRC_STATE_DIR": f"{work}/state-{port}",
            "FRC_OUTPUT_RATE": RATE, "FRC_GPU": "63", "MXL_HISTORY_DURATION_NS": HISTORY, "NMOS_PORT": str(port + NMOS), "NMOS_SEED": f"sender-{port}",
            "NMOS_HOST_ADDRESS": "192.0.2.1", "WEB_PORT": str(port), **more}


def start(port=WEB, **more):
    process = subprocess.Popen([BIN], env=environment(port, **more), stdout=log, stderr=log)
    if wait_for(lambda: call("/readyz", port)[0] == 200 and "id" in get(f"/x-nmos/node/v1.3/senders/{get('/api/v1/info', port)['sender_id']}", port + NMOS), 20) is None:
        expect("ready after the start", False, call("/readyz", port))
    return process


def exit_code(**more):
    process = subprocess.Popen([BIN], env=environment(WEB + 30, **more), stdout=log, stderr=log)
    try:
        return process.wait(4)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
        return "still running"


def stop(process):
    process.send_signal(signal.SIGTERM)
    return process.wait(15)


def patch(kind, body, port=WEB, single=True):
    item = get("/api/v1/info", port)[kind + "_id"]
    if single:
        return call(f"/x-nmos/connection/v1.2/single/{kind}s/{item}/staged", port + NMOS, "PATCH", body)[0]
    return json.loads(call(f"/x-nmos/connection/v1.2/bulk/{kind}s", port + NMOS, "POST", [{"id": item, "params": body}])[1])[0]["code"]


def switch(enable):
    return patch("sender", {"master_enable": enable, **ACTIVE})


def route(port, source):
    output_of = status("output", source)
    return patch("receiver", {"sender_id": None, "master_enable": True, **ACTIVE,
                              "transport_params": [{"mxl_domain_id": output_of["domain_id"], "mxl_flow_id": output_of["flow_id"]}]}, port)


def patch_from(address, body):
    sender = get("/api/v1/info")["sender_id"]
    connection = http.client.HTTPConnection("127.0.0.1", WEB + NMOS, timeout=5, source_address=(address, 0))
    connection.request("PATCH", f"/x-nmos/connection/v1.2/single/senders/{sender}/staged", json.dumps(body), {"Content-Type": "application/json"})
    code = connection.getresponse().status
    connection.close()
    return code


def connection_state():
    sender = get("/api/v1/info")["sender_id"]
    return [get(f"/x-nmos/connection/v1.2/single/senders/{sender}/{name}", WEB + NMOS) for name in ("active", "staged")]


def on_disk(flow):
    return os.path.exists(f"{output}/{flow}.mxl-flow")


def differences(want):
    active, staged = connection_state()
    item = get(f"/x-nmos/node/v1.3/senders/{get('/api/v1/info')['sender_id']}", WEB + NMOS)
    out = status("output")
    ids = active["transport_params"][0]
    said = {"active": active["master_enable"], "staged": staged["master_enable"], "IS-04": item["subscription"]["active"], "disk": on_disk(out["flow_id"]),
            "enabled": out.get("enabled"), "writing": out["writing"],
            "metric": f'mxl_frc_sender_enabled{{sender="FRC Out Video"}} {int(want)}\n'.encode() in call("/metrics")[1] and want}
    same = item["flow_id"] == out["flow_id"] == ids["mxl_flow_id"] and ids["mxl_domain_id"] == out["domain_id"]
    same = same and get(f"/x-nmos/node/v1.3/flows/{out['flow_id']}", WEB + NMOS).get("id") == out["flow_id"]
    return [] if same and all(value is want for value in said.values()) else [said, item["flow_id"], out, ids]


def agree(when, want):
    wait_for(lambda: not differences(want), 1)
    expect(when, not differences(want), differences(want))
    expect(f"{when}: ready", call("/readyz")[0] == 200, call("/readyz"))


def running(port):
    return status("input", port)["state"] == "running"


def switching():
    flow = status("output")["flow_id"]
    before = status("output")["frames"], status("converter")["copied"], status("input")["resyncs"]
    expect("PATCH false", switch(False) == 200)
    agree("off", False)
    expect("both readers see no signal", wait_for(lambda: not running(SOURCE) and not running(READER), 3) is not None)
    expect("the converter goes on while off", running(WEB) and wait_for(lambda: status("converter")["copied"] > before[1] + 50, 5) is not None)
    expect("the input was not touched", status("input")["resyncs"] == before[2])
    frames = status("output")["frames"]
    expect("PATCH false again", switch(False) == 200)
    agree("off twice", False)
    expect("no frames are written", status("output")["frames"] == frames)

    begin = time.monotonic()
    switch(True)
    wait_for(lambda: on_disk(flow) and status("output")["frames"] > frames, 3)
    taken = time.monotonic() - begin
    print(f"        first grain {taken:.2f} s after the PATCH, {status('output')['late']} late in all (on a slow disk the first ones are)")
    expect("the first grain within 1 s", taken < 1, f"{taken:.2f} s")
    agree("on again", True)
    expect("the same flow id", status("output")["flow_id"] == flow)
    expect("both readers are back", wait_for(lambda: running(SOURCE) and running(READER), 3) is not None)


def transport_params():
    own = connection_state()
    foreign = [{"mxl_flow_id": "11111111-1111-4111-8111-111111111111"}, {"mxl_domain_id": "11111111-1111-4111-8111-111111111111"}, {"mxl_flow_id": "x"}]
    later = {"activation": {"mode": "activate_scheduled_relative", "requested_time": "1:0"}}
    codes = [patch("sender", {"master_enable": False, "transport_params": [leg], **more}, single=single)
             for leg in foreign for more in ({}, ACTIVE, later) for single in (True, False)]
    expect("a foreign id is refused: staged, at once, scheduled, bulk", set(codes) == {400}, codes)
    expect("a refused PATCH changes nothing", connection_state() == own, connection_state())
    codes = [patch("receiver", {"transport_params": [{key: "x"}], **more}, single=single)
             for key in ("mxl_flow_id", "mxl_domain_id") for more in ({}, ACTIVE) for single in (True, False)]
    expect("receiver: an id that is not a UUID is refused", set(codes) == {400}, codes)
    null = [{"mxl_domain_id": None, "mxl_flow_id": None}]
    expect("receiver: null is accepted", patch("receiver", {"master_enable": False, "transport_params": null, **ACTIVE}) == 200)
    expect("receiver: null switches off", wait_for(lambda: status("input")["state"] == "not_routed", 2) is not None)
    route(WEB, SOURCE)
    expect("receiver: routed again", wait_for(lambda: running(WEB), 3) is not None)
    for single in (True, False):
        expect("null ids with false", patch("sender", {"master_enable": False, "transport_params": null, **ACTIVE}, single=single) == 200)
        agree("off with null", False)
        expect("null ids with true", patch("sender", {"master_enable": True, "transport_params": null, **ACTIVE}, single=single) == 200)
        agree("on with null", True)
    expect("auto", patch("sender", {"transport_params": [{"mxl_domain_id": "auto", "mxl_flow_id": "auto"}], **ACTIVE}) == 200)
    agree("on with auto", True)


def main():
    running_now = {port: start(port) for port in (SOURCE, WEB, READER)}
    try:
        agree("on at the start", True)
        route(WEB, SOURCE), route(SOURCE, WEB), route(READER, WEB)
        expect("the input and two readers run", wait_for(lambda: running(WEB) and running(SOURCE) and running(READER), 5) is not None)
        switching()
        transport_params()

        expect("staged only changes nothing", patch("sender", {"master_enable": False}) == 200 and connection_state()[0]["master_enable"] and status("output")["writing"])
        patch("sender", {"master_enable": True})
        later = {"master_enable": False, "activation": {"mode": "activate_scheduled_relative", "requested_time": "2:0"}}
        answers = patch_from("127.0.0.2", later), patch_from("127.0.0.3", {"master_enable": True, **ACTIVE})
        expect("off is scheduled, another client is refused meanwhile", answers == (202, 423), answers)
        expect("still on until then", status("output")["writing"])
        wait_for(lambda: not status("output")["enabled"], 4)
        agree("off at the scheduled time", False)

        flow = status("output")["flow_id"]
        expect("exit 143", stop(running_now[WEB]) == 143, running_now[WEB].returncode)
        running_now[WEB] = start()
        agree("off after a restart", False)
        os.rename(output, f"{work}/gone")
        switch(True)
        agree("on after the domain was removed", True)
        running_now[WEB].kill()
        running_now[WEB].wait()
        expect("a killed process leaves its flow", on_disk(flow))
        with open(f"{work}/state-{WEB}/senders.json", "w") as file:
            file.write('{"senders":[{"output":1,"video":true,"enable":false}]}')
        running_now[WEB] = start()
        agree("off after a kill: the old flow is gone", False)
        stop(running_now[WEB])
        running_now[WEB] = start()
        switch(True)
        agree("on", True)
        with open(work + "/log") as text:
            lines = [json.loads(line) for line in text if '"sender_enabled"' in line or '"sender_disabled"' in line]
        clients = [line["client"] for line in lines]
        expect("every change is logged once, with the client", clients == ["127.0.0.1"] * 6 + ["127.0.0.2"] + ["127.0.0.1"] * 2, lines)

        other, wanted = "33333333-3333-4333-8333-33333333aaaa", "44444444-4444-4444-8444-44444444bbbb"
        directory = f"{root}/{WEB + 30}"
        os.mkdir(directory)
        with open(directory + "/domain_def.json", "w") as file:
            json.dump({"id": other.upper()}, file)
        expect("an output directory with another id: exit 78", exit_code(MXL_OUTPUT_DOMAIN_ID=wanted) == 78)
        expect("nothing was written there", os.listdir(directory) == ["domain_def.json"], os.listdir(directory))
        expect("the same id in other letters runs", exit_code(MXL_OUTPUT_DOMAIN_ID=other) == "still running")
        expect("without a configured id it runs", exit_code() == "still running")
        expect("two names, two values: exit 78", exit_code(STATE_DIR=work + "/other") == 78)
        expect("an empty value is not set", exit_code(STATE_DIR="", LOG_LEVEL="", NMOS_ENABLE="") == "still running")
    finally:
        for process in running_now.values():
            if process.poll() is None:
                process.kill()
                process.wait()
        log.close()
        if failed:
            with open(work + "/log") as text:
                print("".join(text.readlines()[-20:]), file=sys.stderr)
        print("test files left in " + work)
    print(f"failed: {len(failed)}" if failed else "sender enable: ok")
    return 1 if failed else 0


log = open(work + "/log", "w")
sys.exit(main())
