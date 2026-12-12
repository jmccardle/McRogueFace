# McRogueFace Game-to-API Bridge

A general-purpose API layer that exposes any McRogueFace game to external clients (LLMs, accessibility tools, Twitch integrations, testing harnesses).

## Quick Start

```python
# In your game script (scripts/ is on the engine's sys.path)
from api import start_server

server = start_server(8765)      # 127.0.0.1 only; port 0 picks a free port
print(server.url, server.token)  # http://127.0.0.1:8765 and the access token
```

The server never starts by itself. When it starts it prints one line: where it
listens and the header every request must carry.

```
[API] Game API listening on http://127.0.0.1:8765 (loopback only); every request needs the header 'Authorization: Bearer q3V...'
```

```bash
TOKEN=q3V...                                  # from that line, or server.token
curl -H "Authorization: Bearer $TOKEN" http://127.0.0.1:8765/health
```

## Access rules

The API shows the whole scene (with `?omniscient=true`, what the player cannot see),
takes screenshots and sends input, so it answers only a client that was given access.
The checks run in this order, before any endpoint:

| Check | Refused with |
|-------|--------------|
| `Host` must be `localhost:<port>`, `127.0.0.1:<port>` or `[::1]:<port>` (blocks DNS rebinding) | 403 |
| An `Origin` header must be on the allow-list (default: empty) | 403 |
| `Authorization: Bearer <token>` on every endpoint, `/health` included | 401 |
| `Host`, `Origin`, `Authorization`, `Content-Type` and `Content-Length` each at most once | 400 |
| POST: `Content-Type: application/json` | 415 |
| POST: a `Content-Length` (411 without, 400 if malformed) of at most 64 KiB | 413 |

- **Loopback only.** The server binds `127.0.0.1`; there is no argument to bind
  anything else. To reach a game on another machine, forward the port over SSH.
- **Token.** `start_server()` generates a random token each run. To use your own
  (16-256 characters of `A-Z a-z 0-9 . _ ~ + / -`), pass it in; it is then not printed.
  There is no way to run without one.

  ```python
  import os
  server = start_server(8765, token=os.environ["MY_GAME_API_TOKEN"])
  ```

- **Browsers.** No CORS header is sent, so a web page cannot read the API, and any
  request carrying an `Origin` header (every cross-origin `fetch`, every form POST) is
  refused. If your client *is* a web page, name its origin exactly as the browser sends
  it; that origin is echoed back in `Access-Control-Allow-Origin` (never `*`). The page
  still needs the token.

  ```python
  server = start_server(8765, allowed_origins=["http://localhost:3000"])
  ```

- **Fail early.** `start_server()` raises on a port in use (`OSError`), a bad port,
  token or origin (`ValueError`/`TypeError`), and when a server is already running
  (`RuntimeError`; call `stop_server()` first).
- Errors are JSON (`{"error": "..."}`); details of an internal error go to the game's
  console, not to the client.

A Python client:

```python
import json, urllib.request

def call(server_url, token, path, payload=None):
    headers = {"Authorization": f"Bearer {token}"}
    data = None
    if payload is not None:
        headers["Content-Type"] = "application/json"
        data = json.dumps(payload).encode()
    request = urllib.request.Request(server_url + path, data=data, headers=headers)
    with urllib.request.urlopen(request) as response:
        return json.load(response)

call("http://127.0.0.1:8765", token, "/input", {"action": "key", "key": "W"})
```

Use `127.0.0.1`, not `localhost`, in URLs. The server listens on the IPv4 loopback
address only, but `localhost` usually resolves to `::1` first: curl and browsers try
`[::1]:8765` before falling back, and any other local user who listens on that port
could be handed your token. A `Host: localhost:<port>` header is still accepted, so a
client that connects to `127.0.0.1` may name itself either way.

Do not call the API from the game's own main thread (a Timer callback, say): the
server waits for the frame to finish and the frame waits for your request.
`stop_server()` is the exception: it may be called from anywhere, including a Timer or
key callback. It closes the listening socket at once and never waits for a request, so
a request that was waiting for the frame lock cannot hang the game; it is answered 503
(or dropped) when it gets the lock.

**Slow clients.** Each connection has its own thread (at most 16). A client has
`REQUEST_HEADER_DEADLINE_SECONDS` (1) to send its request line and headers and then
`REQUEST_DEADLINE_SECONDS` (5) for the body, so a client that trickles bytes is
disconnected and delays nobody. When all 16 slots are in use, the oldest connection that
has not yet sent its headers is dropped to make room; if every one has, the new
connection is closed unanswered. The body of a refused request is not waited for.
A request with `Transfer-Encoding` is refused (501): send a `Content-Length`.
`/screenshot` answers 503 when the engine cannot render (no display).

## API Endpoints

The examples below assume `TOKEN` is set and use this shorthand:

```bash
AUTH="Authorization: Bearer $TOKEN"
```

### GET /health
Health check endpoint (needs the token, like every endpoint).

```bash
curl -H "$AUTH" http://127.0.0.1:8765/health
```

### GET /scene
Returns the current scene graph with all UI elements.

```bash
curl -H "$AUTH" http://127.0.0.1:8765/scene

# Omniscient mode (see all entities, ignoring FOV)
curl -H "$AUTH" "http://127.0.0.1:8765/scene?omniscient=true"
```

**Query Parameters:**
- `omniscient`: If `true`, show all entities regardless of FOV. Default is `false` (respect perspective).

**Response includes:**
- Scene name
- Viewport dimensions
- All UI elements with type, bounds, visibility, interactivity
- Nested children
- Type-specific properties (text for Caption, grid_size for Grid, etc.)
- `perspective_mode`: Either "respect_fov" or "omniscient"

**Grid Perspective Support:**

When a Grid has a `perspective` entity set (typically the player), the API respects
field-of-view by default. Only entities visible to the perspective entity are returned.

```json
{
  "type": "Grid",
  "entities": [...],  // Only entities in FOV
  "perspective": {
    "enabled": true,
    "entity_name": "player",
    "entity_pos": {"x": 5, "y": 5},
    "fov_radius": 10,
    "hidden_entities": 3,
    "note": "Entities filtered by FOV - only showing what perspective entity can see"
  }
}
```

Use `?omniscient=true` to bypass FOV filtering and see all entities (useful for
debugging or when partial information isn't needed). **It exposes everything the player
is not allowed to see**: entities outside the perspective entity's current field of
view, their positions and properties. A game whose client plays as the player should
not hand its token to anything that may send this flag; the token is all-or-nothing.

### GET /affordances
Returns only interactive elements with semantic labels.

```bash
curl -H "$AUTH" http://127.0.0.1:8765/affordances
```

Response includes:
- List of clickable elements with:
  - `id`: Unique affordance ID (for click_affordance)
  - `label`: Human-readable label (button text or element name)
  - `type`: Affordance type (button, text_button, icon_button, interactive_grid)
  - `bounds`: Position and size
  - `actions`: Available actions (click, hover, grid_cell_click)
  - `hint`: Developer label if different from display label
- Default keyboard hints

### GET /screenshot
Returns a screenshot of the current game state.

```bash
# Binary PNG
curl -H "$AUTH" http://127.0.0.1:8765/screenshot -o screenshot.png

# Base64 JSON
curl -H "$AUTH" "http://127.0.0.1:8765/screenshot?format=base64"
```

### GET /metadata
Returns game metadata for LLM context.

```bash
curl -H "$AUTH" http://127.0.0.1:8765/metadata
```

### POST /input
Inject keyboard or mouse input. The body is a JSON object and the `Content-Type` must be
`application/json`. `interval`/`duration` fields may add up to at most 2 seconds per
action and `clicks` to at most 10.

An action is validated completely before any of it is sent: a bad one (unknown key,
untypeable character, wrong type, out-of-range coordinate, no such cell or affordance)
is a `400` and the game saw nothing. Each key or button press runs under its own short
hold of the frame lock and the waits (`interval`, `duration`) happen outside it, so the
game keeps running between them; if a step fails, keys and buttons the action still
holds are released. One action runs at a time. `grid_click` takes `cell` (`{"x","y"}`),
optional `grid_id` (the grid's `name`; default the first grid in the scene).

```bash
# Click at coordinates
curl -H "$AUTH" -H "Content-Type: application/json" \
  -d '{"action":"click","x":150,"y":100}' \
  http://127.0.0.1:8765/input

# Click affordance by label (fuzzy match)
curl -H "$AUTH" -H "Content-Type: application/json" \
  -d '{"action":"click_affordance","label":"Play"}' \
  http://127.0.0.1:8765/input

# Press a key
curl -H "$AUTH" -H "Content-Type: application/json" \
  -d '{"action":"key","key":"W"}' \
  http://127.0.0.1:8765/input

# Type text
curl -H "$AUTH" -H "Content-Type: application/json" \
  -d '{"action":"type","text":"Hello"}' \
  http://127.0.0.1:8765/input

# Key combination
curl -H "$AUTH" -H "Content-Type: application/json" \
  -d '{"action":"hotkey","keys":["ctrl","s"]}' \
  http://127.0.0.1:8765/input
```

### GET /wait
Long-poll endpoint that returns when scene state changes.

```bash
curl -H "$AUTH" "http://127.0.0.1:8765/wait?timeout=30&scene_hash=abc123"
```

`timeout` is in seconds, 0 to 60. A long poll holds only its own connection.

## Customizing Game Metadata

Games can provide rich metadata for external clients:

```python
from api.metadata import (
    set_game_info,
    set_controls,
    set_keyboard_hints,
    set_custom_hints,
)

set_game_info(
    name="My Game",
    version="1.0.0",
    description="A puzzle roguelike"
)

set_controls({
    "movement": "W/A/S/D",
    "attack": "Space",
})

set_keyboard_hints([
    {"key": "W", "action": "Move up"},
    {"key": "Space", "action": "Attack"},
])

set_custom_hints("""
Strategy tips:
- Always check corners
- Save potions for boss fights
""")
```

## Affordance Detection

The API automatically detects interactive elements:

1. **Buttons**: Frame with on_click + Caption child
2. **Icon Buttons**: Frame with on_click + Sprite child
3. **Interactive Grids**: Grid with on_cell_click
4. **Text Buttons**: Caption with on_click

Labels are extracted from:
1. Caption text inside the element
2. Element's `name` property (developer hint)

Set meaningful `name` properties on your interactive elements for best results:

```python
button = mcrfpy.Frame(...)
button.name = "attack_button"  # Will show in affordances
```

## Use Cases

- **LLM Co-Play**: AI analyzes game state via /scene and /affordances, sends moves via /input
- **Accessibility**: Screen readers can get semantic labels from /affordances
- **Twitch Plays**: Aggregate chat votes and inject via /input
- **Automated Testing**: Query state, inject inputs, verify outcomes

## Architecture

```
┌─────────────────────────────────┐
│     McRogueFace Game Loop       │
│  (Main Thread - renders game)   │
└────────────────┬────────────────┘
                 │
┌────────────────┴────────────────┐
│   API Server (Background Thread)│
│  - Introspects scene graph      │
│  - Injects input via automation │
└────────────────┬────────────────┘
                 │ HTTP 127.0.0.1:8765 + token
                 ▼
┌─────────────────────────────────┐
│       External Clients          │
│  (LLMs, tests, accessibility)   │
└─────────────────────────────────┘
```

The API server runs in daemon threads (one accepts, one per connection, one takes
screenshots) and touches the engine (reading the scene, taking a screenshot, injecting
input) only inside `mcrfpy.lock()`, held for the read or mutation itself and never across
a wait, a PNG encode or network I/O. In headless mode that lock opens once per `mcrfpy.step()`, so a
headless game must keep stepping for requests to be answered. If the engine is shutting
down the answer is 503.
