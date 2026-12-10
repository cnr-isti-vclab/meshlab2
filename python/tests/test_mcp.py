import json
import subprocess
import sys
from pathlib import Path

import pytest


ROOT = Path(__file__).resolve().parents[2]
SAMPLE_MESH = ROOT / "tests/data/simple.off"


class Client:
    """Talks to `python -m pymeshlab2.mcp` the way an MCP client does, over its stdio."""

    def __init__(self):
        self.proc = subprocess.Popen([sys.executable, "-m", "pymeshlab2.mcp"],
                                     stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.DEVNULL, text=True, encoding="utf-8")
        self.next_id = 0

    def request(self, method, params=None):
        self.next_id += 1
        self.send({"jsonrpc": "2.0", "id": self.next_id, "method": method,
                   "params": params or {}})
        # Every line on stdout must be a protocol message: json.loads fails on anything
        # a filter printed there.
        reply = json.loads(self.proc.stdout.readline())
        assert reply["id"] == self.next_id
        return reply

    def send(self, message):
        self.proc.stdin.write(json.dumps(message) + "\n")
        self.proc.stdin.flush()

    def call(self, tool, **arguments):
        result = self.request("tools/call", {"name": tool, "arguments": arguments})["result"]
        text = result["content"][0]["text"]
        if result["isError"]:
            return text, True
        try:
            return json.loads(text), False
        except ValueError:
            return text, False

    def close(self):
        self.proc.stdin.close()
        assert self.proc.wait(timeout=30) == 0


@pytest.fixture
def client():
    c = Client()
    init = c.request("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                    "clientInfo": {"name": "test", "version": "0"}})["result"]
    assert init["protocolVersion"] == "2025-06-18"
    assert "tools" in init["capabilities"]
    c.send({"jsonrpc": "2.0", "method": "notifications/initialized"})
    yield c
    c.close()


@pytest.mark.smoke
def test_mcp_tools_drive_a_document(client, tmp_path):
    tools = {t["name"] for t in client.request("tools/list")["result"]["tools"]}
    assert {"list_filters", "search_filters", "describe_filter", "apply_filter",
            "get_document_state", "load_mesh", "save_mesh"} <= tools

    found, _ = client.call("search_filters", query="isotropic remeshing")
    assert "remesh_isotropically_vcglib" in [f["python_name"] for f in found[:3]]
    # The app's search, aliases included: a rejected synonym leads to its verb.
    found, _ = client.call("search_filters", query="decimate")
    assert found and all(f["python_name"].startswith("simplify_") for f in found[:3])

    # The first search to reach Reconstruction brings its guide, once.
    def contents(query):
        reply = client.request("tools/call", {"name": "search_filters",
                                              "arguments": {"query": query}})["result"]
        return [c["text"] for c in reply["content"]]
    first = contents("reconstruct surface")
    assert len(first) == 2 and first[1].startswith("# Choosing a reconstructor")
    assert len(contents("screened poisson")) == 1

    catalogue, _ = client.call("list_filters", category="Measurement")
    assert "measure_mesh_summary" in catalogue and "## Measurement" in catalogue

    state, _ = client.call("load_mesh", path=str(SAMPLE_MESH))
    assert state["layers"][0]["faces"] == 1
    assert state["layers"][0]["bbox_diagonal"] == pytest.approx(2 ** 0.5)

    # The display name, as list_filters shows it, works as well as the python name.
    described, _ = client.call("describe_filter", filter="Remesh Isotropically (vcglib)")
    target = next(p for p in described["parameters"] if p["id"] == "TargetLen")
    assert target["default"] == pytest.approx(0.01 * 2 ** 0.5)

    run, _ = client.call("apply_filter", filter="subdivide_by_midpoint")
    assert run["success"]
    assert run["document"]["layers"][0]["faces"] > 1

    out = tmp_path / "out.ply"
    _, error = client.call("save_mesh", path=str(out))
    assert not error and out.is_file()


@pytest.mark.smoke
def test_mcp_failures_reach_the_model(client):
    text, error = client.call("apply_filter", filter="no_such_filter")
    assert error and "no_such_filter" in text
    # A filter that cannot run on an empty document says so, and the server stays up.
    run, error = client.call("apply_filter", filter="subdivide_by_midpoint")
    assert error or not run["success"]
    state, _ = client.call("get_document_state")
    assert state["layers"] == []
    assert client.request("tools/call", {"name": "nope"})["error"]["code"] == -32602
