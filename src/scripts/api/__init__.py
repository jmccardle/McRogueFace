"""McRogueFace Game-to-API Bridge

Exposes any McRogueFace game to external clients (LLMs, accessibility tools,
Twitch integrations, testing harnesses) via a background HTTP server on the
loopback interface.

Usage:
    import api
    server = api.start_server(port=8765)
    # prints where it listens and the access token; also server.token, server.url

    # client:  curl -H "Authorization: Bearer <token>" http://127.0.0.1:8765/scene

The server never starts on its own. See README.md for the access rules.
"""

from typing import Iterable, Optional

from .server import GameAPIServer

__version__ = "0.1.0"
__all__ = ["start_server", "stop_server", "get_server"]

_server = None


def start_server(port: int = 8765, *, token: Optional[str] = None,
                 allowed_origins: Optional[Iterable[str]] = None) -> GameAPIServer:
    """Start the API server on 127.0.0.1 and return it.

    Args:
        port: TCP port to listen on (default: 8765); 0 picks a free port,
            which the returned server's ``port`` then names.
        token: Access token clients must send as ``Authorization: Bearer <token>``
            on every request. None (the default) generates a random one, which is
            printed and available as ``.token``. A token you pass must be 16-256
            characters of ``A-Z a-z 0-9 . _ ~ + / -``.
        allowed_origins: Web origins whose pages may call the API from a browser,
            as exact strings (``["http://localhost:3000"]``). Default: none, and a
            request carrying any other ``Origin`` is refused.

    Returns:
        The GameAPIServer instance (``.port``, ``.token``, ``.url``).

    Raises:
        RuntimeError: a server is already running (call stop_server() first).
        OSError: the port cannot be bound, for example because it is in use.
        TypeError, ValueError: a bad port, token or origin.
    """
    global _server
    if _server is not None:
        raise RuntimeError(
            f"the Game API server is already running on port {_server.port}; "
            "call stop_server() before starting another")
    server = GameAPIServer(port, token=token, allowed_origins=allowed_origins)
    server.start()
    _server = server
    return server


def stop_server() -> None:
    """Stop the API server if running."""
    global _server
    if _server is not None:
        _server.stop()
        _server = None


def get_server() -> Optional[GameAPIServer]:
    """Get the current server instance, or None if not running."""
    return _server
