#!/usr/bin/env python3
"""Drag and Drop (Grid) Demo - Drag entities between grid cells

Interactive controls:
    Left click + drag: Move entity to new cell
    Right click, or release outside the grid: Cancel the drag
    ESC: Cancel the drag, or exit the demo (run by the cookbook launcher, Esc is its own: back to the menu)

This demonstrates:
    - Grid entity dragging with on_click and on_cell_enter
    - ColorLayer for cell highlighting
    - Collision detection (can't drop on occupied cells)
    - Visual feedback during drag
"""
import mcrfpy
import sys


# Item data for sprites
ITEMS = [
    (103, "Shortsword"),   # +1 atk
    (104, "Longsword"),    # +2 atk
    (117, "Hammer"),       # +2 atk
    (119, "Axe"),          # +3 atk
    (101, "Buckler"),      # +1 def
    (102, "Shield"),       # +2 def
    (115, "Health Pot"),
    (116, "Mana Pot"),
    (129, "Wand"),         # +1 atk, +4 int
    (114, "Str Potion"),
]


class GridDragDropDemo:
    """Demo showing entity drag and drop on a grid."""

    START_COLOR = (255, 255, 100, 200)   # the cell the dragged item came from
    FREE_COLOR = (100, 255, 100, 200)    # a cell it can be dropped on
    TAKEN_COLOR = (255, 100, 100, 200)   # a cell another item is on

    def __init__(self):
        self.scene = mcrfpy.Scene("demo_drag_drop_grid")
        self.ui = self.scene.children
        self.grid = None
        self.tile_layer = None
        self.color_layer = None
        self.dragging_entity = None
        self.drag_start_cell = None
        self.names = {}   # sprite index -> item name
        self.setup()

    def setup(self):
        """Build the demo UI."""
        # Background
        bg = mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(20, 25, 30))
        self.ui.append(bg)

        # Title
        title = mcrfpy.Caption(
            text="Grid Drag & Drop",
            pos=(512, 30),
            font_size=28,
            fill_color=(255, 255, 255)
        )
        title.outline = 2
        title.outline_color = (0, 0, 0)
        title.x = 512 - title.w / 2   # a Caption's pos is its top-left corner
        self.ui.append(title)

        # Status caption
        self.status = mcrfpy.Caption(
            text="",
            pos=(512, 90),
            font_size=16,
            fill_color=(180, 180, 180)
        )
        self.ui.append(self.status)
        self._set_status("Click and drag items to rearrange", (180, 180, 180))

        # Create grid - zoom in constructor for proper centering
        grid_size = (10, 8)
        cell_size = 48
        grid_pixel_size = (grid_size[0] * cell_size, grid_size[1] * cell_size)
        grid_pos = ((1024 - grid_pixel_size[0]) // 2, 150)

        self.grid = mcrfpy.Grid(
            pos=grid_pos,
            size=grid_pixel_size,
            grid_size=grid_size,
            texture=mcrfpy.default_texture,
            zoom=3.0  # Each cell is 16px * 3 = 48px
        )

        # A new grid has one tile layer: fill it with floor tiles
        self.tile_layer = self.grid.layers[0]
        self.tile_layer.z_index = -3
        self.tile_layer.fill(48)  # Floor tile

        # A checkerboard tint, so the cells can be told apart
        checker = mcrfpy.ColorLayer(name="checker", z_index=-2)
        self.grid.add_layer(checker)
        for y in range(grid_size[1]):
            for x in range(grid_size[0]):
                if (x + y) % 2:
                    checker.set((x, y), (0, 0, 0, 30))

        # Add color layer for highlighting (above tiles, below entities)
        self.color_layer = mcrfpy.ColorLayer(name="highlight", z_index=-1)
        self.grid.add_layer(self.color_layer)

        # Cell callbacks get the cell. A press on_cell_click consumes (returns True) captures
        # the mouse for the grid, so on_click gets the release wherever it happens.
        self.grid.on_cell_click = self._on_cell_click
        self.grid.on_cell_enter = self._on_cell_enter
        self.grid.on_click = self._on_grid_click

        self.ui.append(self.grid)

        # Add some entities to the grid
        self._populate_grid()

        # Instructions
        for i, text in enumerate((
                "Press on an item, drag it, release it on a free cell",
                "Yellow: where it came from | Green: free | Red: occupied",
                "Right click or release outside the grid: Cancel | ESC to exit")):
            instr = mcrfpy.Caption(
                text=text,
                pos=(512, 560 + i * 24),
                font_size=14,
                fill_color=(150, 150, 150)
            )
            instr.x = 512 - instr.w / 2
            self.ui.append(instr)

    def _set_status(self, text, color):
        """Show a status line, centered."""
        self.status.text = text
        self.status.fill_color = color
        self.status.x = 512 - self.status.w / 2

    def _populate_grid(self):
        """Add entities to the grid in a scattered pattern."""
        # Place items at various positions
        positions = [
            (1, 1), (3, 1), (5, 2), (7, 1),
            (2, 4), (4, 3), (6, 5), (8, 4),
            (1, 6), (5, 6)
        ]

        for (x, y), (sprite_idx, name) in zip(positions, ITEMS):
            entity = mcrfpy.Entity(grid_pos=(x, y), sprite_index=sprite_idx)
            self.grid.entities.append(entity)
            self.names[sprite_idx] = name

    def _get_entity_at(self, x, y):
        """Get the entity on a cell (other than the one being dragged), or None."""
        for entity in self.grid.at(x, y).entities:
            if entity is not self.dragging_entity:
                return entity
        return None

    def _on_cell_click(self, cell_pos, button, action):
        """Handle a press or release on a cell: drag start/end. True = handled (consumed)."""
        x, y = int(cell_pos.x), int(cell_pos.y)

        if button == mcrfpy.MouseButton.RIGHT:
            if action == mcrfpy.InputState.PRESSED and self.dragging_entity:
                self._cancel_drag("Drag cancelled")
                return True
            return None
        if button != mcrfpy.MouseButton.LEFT:
            return None

        if action == mcrfpy.InputState.PRESSED:
            # Start drag if there's an entity here
            entity = self._get_entity_at(x, y)
            if entity and not self.dragging_entity:
                self.dragging_entity = entity
                self.drag_start_cell = (x, y)
                name = self.names[entity.sprite_index]
                self._set_status(f"Dragging {name} from ({x}, {y})", (100, 200, 255))

                # Highlight start cell yellow
                self.color_layer.set((x, y), self.START_COLOR)
                return True   # the press captures the mouse: the drop arrives here or on_click

        elif action == mcrfpy.InputState.RELEASED:
            if self.dragging_entity:
                # Drop the entity
                target_cell = (x, y)

                if target_cell == self.drag_start_cell:
                    # Dropped in same cell - no change
                    self._cancel_drag("Cancelled - same cell")
                elif self._get_entity_at(x, y):
                    # Can't drop on occupied cell
                    self._cancel_drag(f"Can't drop on occupied cell ({x}, {y})", (255, 100, 100))
                else:
                    # Valid drop - move entity
                    self.dragging_entity.grid_pos = target_cell
                    self._end_drag()
                    self._set_status(f"Moved to ({x}, {y})", (100, 255, 100))
                return True
        return None

    def _on_grid_click(self, pos, button, action):
        """Handle a release outside the grid.

        The press on_cell_click consumed captured the mouse for the grid, so the release
        arrives here wherever it happens; outside the grid there is no cell, and no
        on_cell_click.
        """
        if (button == mcrfpy.MouseButton.LEFT and action == mcrfpy.InputState.RELEASED
                and self.dragging_entity and not self._inside_grid(pos)):
            self._cancel_drag("Drag cancelled - released outside the grid")

    def _inside_grid(self, pos):
        """True if a screen position is over the grid."""
        origin = self.grid.global_position
        return (origin.x <= pos.x < origin.x + self.grid.w and
                origin.y <= pos.y < origin.y + self.grid.h)

    def _on_cell_enter(self, cell_pos):
        """Handle cell hover during drag."""
        if not self.dragging_entity:
            return

        x, y = int(cell_pos.x), int(cell_pos.y)

        # Clear previous highlights, then re-highlight the start cell
        self._clear_highlights()
        self.color_layer.set(self.drag_start_cell, self.START_COLOR)

        # Highlight current cell
        if (x, y) != self.drag_start_cell:
            if self._get_entity_at(x, y):
                self.color_layer.set((x, y), self.TAKEN_COLOR)  # Red - can't drop
            else:
                self.color_layer.set((x, y), self.FREE_COLOR)  # Green - can drop
        if not self._get_entity_at(x, y):
            # Move entity preview
            self.dragging_entity.grid_pos = (x, y)

    def _clear_highlights(self):
        """Clear all cell color highlights."""
        self.color_layer.fill((0, 0, 0, 0))

    def _end_drag(self):
        """Forget the drag in progress."""
        self._clear_highlights()
        self.dragging_entity = None
        self.drag_start_cell = None

    def _cancel_drag(self, message, color=(180, 180, 180)):
        """Put the dragged entity back where it came from."""
        self.dragging_entity.grid_pos = self.drag_start_cell
        self._end_drag()
        self._set_status(message, color)

    def on_key(self, key, state):
        """Handle keyboard input."""
        if state != mcrfpy.InputState.PRESSED:
            return
        if key == mcrfpy.Key.ESCAPE:
            # Cancel any drag in progress
            if self.dragging_entity:
                self._cancel_drag("Drag cancelled")
                return

            sys.exit(0)

    def activate(self):
        """Activate the demo scene."""
        self.scene.on_key = self.on_key
        mcrfpy.current_scene = self.scene


demo = None


def main():
    """Run the demo."""
    global demo
    demo = GridDragDropDemo()
    demo.activate()


if __name__ == "__main__":
    main()
