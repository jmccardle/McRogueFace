#!/usr/bin/env python3
"""Click to Pick Up Demo - Toggle-based inventory interaction

Interactive controls:
    Left click on item: Pick up item (cursor changes)
    Left click on empty cell: Place item
    Right click on the grid: Cancel pickup
    ESC: Cancel pickup, or exit the demo (run by the cookbook launcher, Esc is its own: back to the menu)

This demonstrates:
    - Click-to-toggle pickup mode (not hold-to-drag)
    - Cursor sprite following mouse
    - ColorLayer for cell highlighting
    - Inventory organization pattern
"""
import mcrfpy
import sys


# Item data for sprites
ITEMS = [
    (103, "Shortsword"),
    (104, "Longsword"),
    (117, "Hammer"),
    (119, "Axe"),
    (101, "Buckler"),
    (102, "Shield"),
    (115, "Health Pot"),
    (116, "Mana Pot"),
    (129, "Wand"),
    (130, "Staff"),
    (114, "Str Potion"),
    (127, "Lesser HP"),
]


class ClickPickupDemo:
    """Demo showing click-to-pickup inventory interaction."""

    SLOT_COLOR = (0, 0, 0, 0)            # a cell with no highlight
    SOURCE_COLOR = (255, 255, 100, 200)  # the cell the held item came from
    FREE_COLOR = (100, 255, 100, 200)    # a cell it can be placed on
    TAKEN_COLOR = (255, 100, 100, 200)   # a cell another item is on

    def __init__(self):
        self.scene = mcrfpy.Scene("demo_click_pickup")
        self.ui = self.scene.children
        self.grid = None
        self.tile_layer = None
        self.color_layer = None

        # Pickup state
        self.held_entity = None
        self.pickup_cell = None
        self.cursor_sprite = None
        self.last_hover_cell = None

        # Track occupied cells
        self.occupied_cells = {}  # (x, y) -> entity

        self.setup()

    def setup(self):
        """Build the demo UI."""
        # Background
        bg = mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(25, 20, 30))
        self.ui.append(bg)

        # Title
        title = mcrfpy.Caption(
            text="Click to Pick Up",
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
        self._set_status("Click an item to pick it up", (180, 180, 180))

        # Create inventory grid - zoom in constructor for proper centering
        grid_size = (8, 6)
        cell_size = 64
        grid_pixel_size = (grid_size[0] * cell_size, grid_size[1] * cell_size)
        grid_pos = ((1024 - grid_pixel_size[0]) // 2, 140)

        self.grid = mcrfpy.Grid(
            pos=grid_pos,
            size=grid_pixel_size,
            grid_size=grid_size,
            texture=mcrfpy.default_texture,
            zoom=4.0  # 16px * 4 = 64px per cell
        )

        # A new grid has one tile layer: fill it with slot tiles
        self.tile_layer = self.grid.layers[0]
        self.tile_layer.z_index = -3
        self.tile_layer.fill(48)  # Floor/slot tile

        # A checkerboard tint, so the slots can be told apart
        checker = mcrfpy.ColorLayer(name="checker", z_index=-2)
        self.grid.add_layer(checker)
        for y in range(grid_size[1]):
            for x in range(grid_size[0]):
                if (x + y) % 2:
                    checker.set((x, y), (0, 0, 0, 30))

        # Add color layer for highlighting (above tiles, below entities)
        self.color_layer = mcrfpy.ColorLayer(name="highlight", z_index=-1)
        self.grid.add_layer(self.color_layer)
        self.color_layer.fill(self.SLOT_COLOR)

        # Add event handlers
        self.grid.on_cell_click = self._on_cell_click
        self.grid.on_cell_enter = self._on_cell_enter
        self.grid.on_move = self._on_grid_move

        self.ui.append(self.grid)

        # Populate with items
        self._populate_grid()

        # Create cursor sprite (initially invisible)
        # This is a Frame with a Sprite child, positioned outside the grid
        self.cursor_frame = mcrfpy.Frame(
            pos=(0, 0),
            size=(64, 64),
            fill_color=(0, 0, 0, 0),  # Transparent
            outline=0
        )
        self.cursor_sprite = mcrfpy.Sprite(
            pos=(0, 0),
            texture=mcrfpy.default_texture,
            sprite_index=0
        )
        self.cursor_sprite.scale = 4.0
        self.cursor_sprite.visible = False
        self.cursor_frame.children.append(self.cursor_sprite)
        self.ui.append(self.cursor_frame)

        # Item name display
        self.item_name = mcrfpy.Caption(
            text="",
            pos=(512, 545),
            font_size=18,
            fill_color=(255, 220, 100)
        )
        self.ui.append(self.item_name)

        # Instructions
        instr = mcrfpy.Caption(
            text="Left click: Pick up / Place | Right click on the grid, or a click on the yellow cell: Cancel | ESC to exit",
            pos=(512, 600),
            font_size=14,
            fill_color=(150, 150, 150)
        )
        instr.x = 512 - instr.w / 2
        self.ui.append(instr)

    def _populate_grid(self):
        """Add items to the grid."""
        # Place items in a pattern
        positions = [
            (0, 0), (2, 0), (4, 1), (6, 0),
            (1, 2), (3, 2), (5, 2), (7, 3),
            (0, 4), (2, 4), (4, 5), (6, 5),
        ]

        for (x, y), (sprite_idx, name) in zip(positions, ITEMS):
            entity = mcrfpy.Entity(grid_pos=(x, y), sprite_index=sprite_idx)
            entity.name = name  # Shown when the item is hovered or held
            self.grid.entities.append(entity)
            self.occupied_cells[(x, y)] = entity

    def _set_status(self, text, color):
        """Show a status line, centered."""
        self.status.text = text
        self.status.fill_color = color
        self.status.x = 512 - self.status.w / 2

    def _set_item_name(self, name):
        """Show an item's name under the grid, centered."""
        self.item_name.text = name
        self.item_name.x = 512 - self.item_name.w / 2

    def _on_cell_click(self, cell_pos, button, action):
        """Handle a click on a cell."""
        if action != mcrfpy.InputState.PRESSED:
            return

        cell = (int(cell_pos.x), int(cell_pos.y))

        if button == mcrfpy.MouseButton.RIGHT:
            # Cancel pickup
            if self.held_entity:
                self._cancel_pickup()
            return

        if button != mcrfpy.MouseButton.LEFT:
            return

        if self.held_entity is None:
            # Try to pick up
            if cell in self.occupied_cells:
                self._pickup_item(cell)
        else:
            # Try to place
            if cell not in self.occupied_cells:
                self._place_item(cell)
            elif cell == self.pickup_cell:
                # Clicked on original cell - cancel
                self._cancel_pickup()

    def _pickup_item(self, cell):
        """Pick up item from cell."""
        entity = self.occupied_cells[cell]
        self.held_entity = entity
        self.pickup_cell = cell

        # Hide the entity
        entity.visible = False

        # Mark source cell yellow
        self.color_layer.set(cell, self.SOURCE_COLOR)

        # Show the item under the mouse: over its cell now, then wherever on_move puts it
        origin = self.grid.global_position
        self.cursor_frame.x = origin.x + cell[0] * 64
        self.cursor_frame.y = origin.y + cell[1] * 64
        self.cursor_sprite.sprite_index = entity.sprite_index
        self.cursor_sprite.visible = True

        # Update status
        name = entity.name
        self._set_status(f"Holding: {name}", (100, 200, 255))
        self._set_item_name(name)

    def _place_item(self, cell):
        """Place held item in cell."""
        x, y = cell

        # Move entity to new position
        self.held_entity.grid_pos = (x, y)
        self.held_entity.visible = True

        # Update tracking
        del self.occupied_cells[self.pickup_cell]
        self.occupied_cells[cell] = self.held_entity

        # Clear source cell highlight
        self.color_layer.set(self.pickup_cell, self.SLOT_COLOR)

        # Clear hover highlight
        if self.last_hover_cell and self.last_hover_cell != self.pickup_cell:
            self.color_layer.set(self.last_hover_cell, self.SLOT_COLOR)

        # Hide cursor
        self.cursor_sprite.visible = False

        # Update status
        self._set_status(f"Placed at ({x}, {y})", (100, 255, 100))
        self._set_item_name("")

        self.held_entity = None
        self.pickup_cell = None
        self.last_hover_cell = None

    def _cancel_pickup(self):
        """Cancel current pickup operation."""
        if self.held_entity:
            # Restore entity visibility
            self.held_entity.visible = True

            # Clear source cell highlight
            self.color_layer.set(self.pickup_cell, self.SLOT_COLOR)

            # Clear hover highlight
            if self.last_hover_cell and self.last_hover_cell != self.pickup_cell:
                self.color_layer.set(self.last_hover_cell, self.SLOT_COLOR)

            # Hide cursor
            self.cursor_sprite.visible = False

            self._set_status("Cancelled", (200, 150, 100))
            self._set_item_name("")

            self.held_entity = None
            self.pickup_cell = None
            self.last_hover_cell = None

    def _on_cell_enter(self, cell_pos):
        """Handle cell hover."""
        cell = (int(cell_pos.x), int(cell_pos.y))

        # Show item name on hover (when not holding)
        if self.held_entity is None:
            if cell in self.occupied_cells:
                entity = self.occupied_cells[cell]
                self._set_item_name(entity.name)
            else:
                self._set_item_name("")
            return

        # Clear previous hover highlight (if different from source)
        if self.last_hover_cell and self.last_hover_cell != self.pickup_cell:
            self.color_layer.set(self.last_hover_cell, self.SLOT_COLOR)

        # Highlight current cell (if different from source)
        if cell != self.pickup_cell:
            if cell in self.occupied_cells:
                self.color_layer.set(cell, self.TAKEN_COLOR)  # Red - can't place
            else:
                self.color_layer.set(cell, self.FREE_COLOR)  # Green - can place

        self.last_hover_cell = cell

    def _on_grid_move(self, pos):
        """Update cursor sprite position.

        Note: #230 - on_move now only receives position, not button/action
        """
        if self.cursor_sprite.visible:
            # Position cursor centered on mouse
            self.cursor_frame.x = pos.x - 32
            self.cursor_frame.y = pos.y - 32

    def on_key(self, key, state):
        """Handle keyboard input."""
        if state != mcrfpy.InputState.PRESSED:
            return

        if key == mcrfpy.Key.ESCAPE:
            if self.held_entity:
                self._cancel_pickup()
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
    demo = ClickPickupDemo()
    demo.activate()


if __name__ == "__main__":
    main()
