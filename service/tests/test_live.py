import re
import threading
import time
from pathlib import Path
from urllib.parse import parse_qs, urlsplit

from conftest import MakeClient, new_project, start_session
from fastapi.testclient import TestClient

from emerick_service.models import LiveShare


def share_live(client: TestClient, session_id: str) -> LiveShare:
    reply = client.post(f"/sessions/{session_id}/live")
    assert reply.status_code == 200, reply.text
    return LiveShare.model_validate(reply.json())


def test_live_link_serves_the_viewer_without_naming_the_session(make_client: MakeClient, viewer_dir: Path) -> None:
    client = make_client(viewer_dir=viewer_dir)
    session_id = start_session(client, new_project(client))
    share = share_live(client, session_id)
    assert share_live(client, session_id) == share
    assert session_id not in share.url
    page = urlsplit(share.url).path
    assert share.events_url == f"{share.url}events"

    redirect = client.get(page, params={"delay": "8"}, follow_redirects=False)
    assert redirect.status_code == 307
    query = {name: values[0] for name, values in parse_qs(urlsplit(redirect.headers["location"]).query).items()}
    assert query == {"live": "events", "delay": "8"}
    assert client.get(redirect.headers["location"]).text == "<html>viewer</html>"
    assert client.get(f"{page}emerick-viewer.wasm").content.startswith(b"\0asm")

    unknown = client.get("/live/nope/")
    assert unknown.status_code == 404
    assert client.post("/sessions/nope/live").status_code == 404
    client.delete(f"/sessions/{session_id}")
    gone = client.get(page)
    assert gone.status_code == 404
    assert session_id not in gone.text


def test_live_events_send_the_project_on_each_change_and_the_transport_until_the_session_ends(
    make_client: MakeClient,
) -> None:
    client = make_client()
    project_id = new_project(client)
    session_id = start_session(client, project_id)
    share = share_live(client, session_id)
    replies: list[str] = []
    reader = threading.Thread(target=lambda: replies.append(client.get(urlsplit(share.events_url).path).text))
    reader.start()
    time.sleep(1)

    call = {
        "jsonrpc": "2.0",
        "id": 1,
        "method": "tools/call",
        "params": {"name": "actions.run", "arguments": {"id": "x"}},
    }
    assert client.post(f"/sessions/{session_id}/mcp", json=call).status_code == 200
    peaks = "audio/.peaks/voice.wav.peaks"
    assert client.put(f"/projects/{project_id}/files/song.erk/{peaks}", content=b"peaks").status_code == 201
    page = urlsplit(share.url).path
    assert client.get(f"{page}{peaks}").content == b"peaks"
    assert client.get(f"{page}audio/.peaks/other.wav.peaks").status_code == 404
    time.sleep(1)
    client.delete(f"/sessions/{session_id}")
    reader.join(10)

    events = replies[0]
    documents = re.findall(r"event: document\nid: (\d+)\ndata: (.*)\n\n", events)
    revisions = [int(revision) for revision, _ in documents]
    assert len(revisions) >= 2
    assert revisions == sorted(set(revisions))
    assert all('"folder"' not in data and '"name":"song"' in data for _, data in documents)
    assert re.search(r'event: live\ndata: \{"revision":\d+,.*"playing":true', events)
    assert events.index("event: document") < events.index("event: live")
