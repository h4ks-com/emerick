import asyncio
import logging
import secrets
from collections.abc import AsyncIterator
from pathlib import Path, PurePosixPath
from typing import Literal

import httpx
from pydantic import BaseModel, ConfigDict, JsonValue, ValidationError

from emerick_service.child import Child, ChildError
from emerick_service.sessions import SessionManager, UnknownSessionError
from emerick_service.storage import contained

log = logging.getLogger(__name__)

POLL_SECONDS = 0.25
CALL_SECONDS = 10
LISTENER_BACKLOG = 64
type EventName = Literal["document", "live"]
NOT_SHARED = "no live session shares this link"


class LiveState(BaseModel):
    model_config = ConfigDict(extra="allow")
    revision: int


class LiveContent(BaseModel):
    live: LiveState


class LiveReply(BaseModel):
    structuredContent: LiveContent  # noqa: N815


class Snapshot(BaseModel):
    revision: int
    name: str
    folder: Path
    document: dict[str, JsonValue]


def server_sent_event(name: EventName, data: str, event_id: int | None = None) -> str:
    id_line = "" if event_id is None else f"id: {event_id}\n"
    return f"event: {name}\n{id_line}data: {data}\n\n"


class LiveFeed:
    """Polls one session for its project and transport while anyone listens, and sends both to every listener."""

    def __init__(self, child: Child, client: httpx.AsyncClient) -> None:
        self.child = child
        self.client = client
        self.folder: Path | None = None
        self._revision: int | None = None
        self._latest: dict[EventName, str] = {}
        self._listeners: set[asyncio.Queue[str | None]] = set()
        self._poller: asyncio.Task[None] | None = None

    async def events(self) -> AsyncIterator[str]:
        """Yield the latest project and transport, then every change, until the session stops answering."""
        queue: asyncio.Queue[str | None] = asyncio.Queue(LISTENER_BACKLOG)
        for event in self._latest.values():
            queue.put_nowait(event)
        self._listeners.add(queue)
        if self._poller is None or self._poller.done():
            self._poller = asyncio.create_task(self._poll())
        try:
            while (event := await queue.get()) is not None:
                yield event
        finally:
            self._listeners.discard(queue)
            if not self._listeners:
                self._poller.cancel()

    def _send(self, event: str | None) -> None:
        for queue in self._listeners:
            if queue.full():
                # We end a listener this far behind, and its browser reconnects and starts from the latest snapshot.
                while not queue.empty():
                    queue.get_nowait()
                queue.put_nowait(None)
            else:
                queue.put_nowait(event)

    def _publish(self, name: EventName, data: str, event_id: int | None = None) -> None:
        self._latest[name] = server_sent_event(name, data, event_id)
        self._send(self._latest[name])

    async def _read_document(self) -> None:
        reply = await self.child.run_action(self.client, "project.document", {}, CALL_SECONDS)
        snapshot = Snapshot.model_validate(reply)
        self._revision = snapshot.revision
        self.folder = snapshot.folder
        self._publish("document", snapshot.model_dump_json(exclude={"folder"}), snapshot.revision)

    async def _poll(self) -> None:
        try:
            while True:
                arguments: dict[str, JsonValue] = {"name": "state.get", "arguments": {"name": "live"}}
                reply = await self.child.rpc(self.client, "tools/call", arguments, CALL_SECONDS)
                live = LiveReply.model_validate(reply).structuredContent.live
                if live.revision != self._revision:
                    await self._read_document()
                self._publish("live", live.model_dump_json())
                await asyncio.sleep(POLL_SECONDS)
        except (ChildError, httpx.HTTPError, ValidationError) as error:
            log.warning("the live feed stopped reading its session: %r", error)
            self._send(None)


class LiveFeeds:
    """Hands out the public links that watch a session, and keeps one feed per watched session."""

    def __init__(self, manager: SessionManager) -> None:
        self.manager = manager
        self._shared: dict[str, str] = {}
        self._feeds: dict[str, LiveFeed] = {}

    def share(self, session_id: str) -> str:
        """Return the session's token, the same one each time.

        :raises UnknownSessionError: when the session is not running.
        """
        self.manager.running_child(session_id)
        self._forget_closed_sessions()
        token = next((token for token, shared in self._shared.items() if shared == session_id), None)
        if token is None:
            token = secrets.token_urlsafe(16)
            self._shared[token] = session_id
        return token

    def feed(self, token: str) -> LiveFeed:
        """:raises UnknownSessionError: when no running session shares this token."""
        self._forget_closed_sessions()
        session_id = self._shared.get(token)
        if session_id is None:
            raise UnknownSessionError(NOT_SHARED)
        # The error names the session, and only its owner may know the id, so we raise our own.
        try:
            child = self.manager.running_child(session_id)
        except UnknownSessionError:
            raise UnknownSessionError(NOT_SHARED) from None
        if session_id not in self._feeds:
            self._feeds[session_id] = LiveFeed(child, self.manager.client)
        return self._feeds[session_id]

    def _forget_closed_sessions(self) -> None:
        self._shared = {token: shared for token, shared in self._shared.items() if shared in self.manager.children}
        self._feeds = {shared: feed for shared, feed in self._feeds.items() if shared in self.manager.children}

    def peaks(self, token: str, name: str) -> Path:
        """Return a peak file from the shared session's bundle.

        :raises UnknownSessionError: when no running session shares this token.
        :raises FileNotFoundError: when the bundle has no such peak file.
        :raises PathEscapeError: when name leaves the bundle.
        """
        feed = self.feed(token)
        folder = feed.folder
        if folder is None or not folder.resolve().is_relative_to(feed.child.project_dir.resolve()):
            raise FileNotFoundError("the live session shares no peaks yet")
        file = contained(folder, name)
        if file.parent.name != ".peaks" or file.suffix != ".peaks" or not file.is_file():
            raise FileNotFoundError(f"the live session has no peak file {PurePosixPath(name).name}")
        return file
