#!/usr/bin/env python3
"""Simple script to start the McRogueFace Game API server (manual testing).

Run with: cd build && ./mcrogueface --exec ../tests/api/run_api_server.py

It prints the access token and ready-to-paste curl commands. Every request needs
the token (see src/scripts/api/README.md); the automated checks are in
tests/regression/issue_724_api_server_access_test.py.
"""

import mcrfpy

print("Creating test scene...", flush=True)

# Create a simple test scene
scene = mcrfpy.Scene("test")
ui = scene.children

font = mcrfpy.Font("assets/McRogueFaceMono-Regular.ttf")

# Title
title = mcrfpy.Caption(text="API Test Scene", pos=(50, 20), font=font, fill_color=(255, 255, 0))
title.font_size = 24
ui.append(title)

# A clickable button
button = mcrfpy.Frame(pos=(50, 80), size=(200, 50), fill_color=(64, 64, 128))
button.name = "test_button"
button.on_click = lambda pos, btn, action: print(f"Button clicked: {action}", flush=True)
button_text = mcrfpy.Caption(text="Click Me", pos=(50, 10), font=font, fill_color=(255, 255, 255))
button.children.append(button_text)
ui.append(button)

# A second button
button2 = mcrfpy.Frame(pos=(50, 150), size=(200, 50), fill_color=(64, 128, 64))
button2.name = "settings_button"
button2.on_click = lambda pos, btn, action: print(f"Settings clicked: {action}", flush=True)
button2_text = mcrfpy.Caption(text="Settings", pos=(50, 10), font=font, fill_color=(255, 255, 255))
button2.children.append(button2_text)
ui.append(button2)

# Status text
status = mcrfpy.Caption(text="API Server running on http://127.0.0.1:8765 (token on the console)", pos=(50, 230), font=font, fill_color=(128, 255, 128))
ui.append(status)

status2 = mcrfpy.Caption(text="Press ESC to exit", pos=(50, 260), font=font, fill_color=(200, 200, 200))
ui.append(status2)

mcrfpy.current_scene = scene

print("Starting API server...", flush=True)

# Start the API server
from api import start_server
server = start_server(8765)

auth = f'-H "Authorization: Bearer {server.token}"'
print("", flush=True)
print("=" * 50, flush=True)
print("API Server is ready!", flush=True)
print("", flush=True)
print("Test endpoints:", flush=True)
for path in ("/health", "/scene", "/affordances", "/metadata"):
    print(f"  curl {auth} {server.url}{path}", flush=True)
print(f"  curl {auth} '{server.url}/screenshot?format=base64' | jq -r .image", flush=True)
print("", flush=True)
print("Input examples:", flush=True)
for payload in ('{"action":"key","key":"W"}', '{"action":"click","x":150,"y":100}'):
    print(f"  curl {auth} -H 'Content-Type: application/json' -d '{payload}' {server.url}/input",
          flush=True)
print("=" * 50, flush=True)
print("", flush=True)

# Key handler
def on_key(key, action):
    if key == mcrfpy.Key.ESCAPE and action == mcrfpy.InputState.PRESSED:
        print("Exiting...", flush=True)
        mcrfpy.exit()

scene.on_key = on_key
