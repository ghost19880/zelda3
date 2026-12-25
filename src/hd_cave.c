// Cave with two exits (option LakeClearing, "Map like A Link Between Worlds"):
//  - north door, area 0x16 (witch's hut): in the cliff seen from behind. Link
//    goes in walking down, seen from the front, and comes out walking up;
//  - south door, area 0x1e (Eastern Palace).
// Both are cracked rock on both sides, as the bombable walls of the game. A
// bomb opens the door it is put at, on its two sides; the other one stays
// closed, also from inside.
// The room is 0xF7, empty in the game (no objects, no entrances).
#include <string.h>
#include "hd_cave.h"
#include "zelda_rtl.h"
#include "variables.h"
#include "config.h"
#include "overworld.h"
#include "dungeon.h"
#include "player.h"
#include "load_gfx.h"
#include "misc.h"
#include "sprite.h"
#include "snes/ppu.h"

enum {
  kTemplateEntrance = 0x2f,  // cave 0xE7: same column of rooms, door at the bottom right
  kRoomX = (kHdCave_Room & 15) * 512,
  kRoomY = (kHdCave_Room >> 4) * 512,
  kNorth = 1, kSouth = 2,
  kNorthArea = 0x16, kSouthArea = 0x1e,
  kOpenBit = 8,  // of save_ow_event_info, free in the game
};

// The south door is in the middle of its wall, three map16 wide: it is half a
// map16 out of the grid, so it takes up all three when it is open
typedef struct CaveDoorOw {
  uint8 area, row, col, n, dx;  // map16 (n from col on); pixels from col to the door, 32 wide
} CaveDoorOw;
static const CaveDoorOw kDoorOw[3] = {
  { 0 },
  { kNorthArea, 29, 12, 2, 0 },
  { kSouthArea, 2, 33, 3, 8 },
};

static bool DoorOpen(int door) {
  return (save_ow_event_info[kDoorOw[door].area] & kOpenBit) != 0;
}

static void OpenDoor(int door) {
  save_ow_event_info[kDoorOw[door].area] |= kOpenBit;
}

// ---------------------------------------------------------------- room

static uint8 g_layout[1024];
static int g_len, g_door_offs;
static bool g_built;

static void Put(int id, int x, int y, int sw, int sh) {
  g_layout[g_len++] = x << 2 | sw;
  g_layout[g_len++] = y << 2 | sh;
  g_layout[g_len++] = id;
}

static void PutCorner(int id, int x, int y) {  // type 2
  uint16 r0 = 0xfc | (x >> 4) | (x & 15) << 12 | (y >> 2) << 8;
  g_layout[g_len++] = r0 & 0xff;
  g_layout[g_len++] = r0 >> 8;
  g_layout[g_len++] = id | (y & 3) << 6;
}

static void Fill(int y, int s, int e) {  // ceiling, blocks of 2x2
  if (s < 0) s = 0;
  if (e > 64) e = 64;
  for (int x = s & ~1; x < e; ) {
    int n = (e - x + 1) / 2;
    if (n > 15) n = 15;
    Put(0x00, x, y, n >> 2, n & 3);
    x += n * 2;
  }
}

// Walls at the sides, from the top: straight ones and diagonals "\\". In the
// caves of the game a diagonal of n steps from x, y takes the place of the
// wall above it from row y + 4 and leaves it, at x + n - 4, from row y + n: so
// each row is of one piece only and the outer edge has no breaks. Here some
// pieces are shorter than an object of the game can be, and they are drawn
// by rows (DrawWalls)
enum { kWall_West, kWall_East, kWall_SouthWest, kWall_NorthEast };
typedef struct CaveWall {
  uint8 type, x, y, n;  // 8x8 tiles; n = rows, or steps of a diagonal
} CaveWall;
static const CaveWall kWalls[] = {
  { kWall_West, 19, 18, 10 },
  { kWall_SouthWest, 25, 28, 4 }, { kWall_West, 25, 32, 10 },
  { kWall_SouthWest, 41, 46, 4 }, { kWall_West, 41, 50, 8 },
  { kWall_East, 29, 18, 4 },
  { kWall_NorthEast, 29, 18, 11 }, { kWall_East, 36, 29, 2 },
  { kWall_NorthEast, 36, 27, 7 }, { kWall_East, 39, 34, 2 },
  { kWall_NorthEast, 39, 32, 10 }, { kWall_East, 45, 42, 2 },
  { kWall_NorthEast, 45, 40, 10 }, { kWall_East, 51, 50, 8 },
};

static int WallFirstRow(const CaveWall *w) {
  return w->type == kWall_NorthEast ? w->y + 4 : w->y;
}

static void DrawWalls(void) {
  static const uint16 kSrc[4] = { 0x2c8, 0x2d8, 0x452, 0x45c };  // objects 0x61, 0x62, 0x0e, 0x0f
  for (int i = 0; i < countof(kWalls); i++) {
    const CaveWall *w = &kWalls[i];
    const uint16 *src = SrcPtr(kSrc[w->type]);
    for (int y = WallFirstRow(w); y < w->y + w->n; y++) {
      uint16 *dst = &dung_bg2[y * 64 + w->x];
      if (w->type <= kWall_East) {
        memcpy(dst, src + ((y - w->y) & 1) * 4, 8);
      } else {
        for (int s = 0; s < w->n; s++)  // each step is a column of 5 tiles
          if ((unsigned)(y - w->y - s) < 5)
            dst[s] = src[y - w->y - s];
      }
    }
  }
}

// Where the ceiling begins in each row, at the sides of the walls
static int OuterL(int y) {
  return y < 32 ? 19 : y < 46 ? 25 : y < 50 ? 35 : 41;
}
static int OuterR(int y) {
  int r = y < 18 ? 33 : 55;
  for (int i = 0; i < countof(kWalls); i++) {
    const CaveWall *w = &kWalls[i];
    if ((w->type & 1) && y >= WallFirstRow(w) && y < w->y + w->n)
      r = w->type == kWall_East ? w->x + 4 : w->x + IntMin(y - w->y, w->n - 1) + 1;
  }
  return r;
}

static void BuildRoom(void) {
  g_len = 0;
  g_layout[g_len++] = 0xe1;  // floors
  g_layout[g_len++] = 0x1c;  // layout 7: a whole room with the walls at its edge
  for (int y = 0; y < 64; y += 2) {
    if (y < 14 || y >= 62)
      Fill(y, 0, 64);
    else
      Fill(y, 0, OuterL(y)), Fill(y, IntMin(OuterR(y), OuterR(y + 1)), 64);
  }
  Put(0x01, 23, 14, 0, 3);  // north wall, with the top exit
  Put(0x02, 23, 28, 0, 1);  // south wall of the top part
  Put(0x02, 29, 42, 0, 3);  // of the middle part
  Put(0x02, 39, 46, 0, 1);  // of the step before the last part
  Put(0x02, 45, 58, 0, 3);  // of the last part, with the exit
  PutCorner(0, 19, 14), PutCorner(2, 29, 14), PutCorner(1, 19, 28);
  PutCorner(1, 25, 42), PutCorner(5, 35, 42), PutCorner(1, 35, 46);
  PutCorner(1, 41, 58), PutCorner(3, 51, 58);
  g_layout[g_len++] = 0xff, g_layout[g_len++] = 0xff;  // end of layer 1
  g_layout[g_len++] = 0xff, g_layout[g_len++] = 0xff;  // layer 2, empty
  g_layout[g_len++] = 0xf0, g_layout[g_len++] = 0xff;  // layer 3, empty, then no doors: see HdCave_AfterRoomDraw
  g_door_offs = g_len;
  g_layout[g_len++] = 0xff, g_layout[g_len++] = 0xff;
  g_built = true;
}

const uint8 *HdCave_RoomLayout(int room, const uint8 *p) {
  if (room != kHdCave_Room)
    return p;
  if (!g_built)
    BuildRoom();
  return g_layout;
}

const uint16 *HdCave_DoorInfo(int room, const uint16 *p) {
  if (room != kHdCave_Room)
    return p;
  if (!g_built)
    BuildRoom();
  return (const uint16 *)(g_layout + g_door_offs);
}

// The two exits are bombable walls of the game (door slots 0 and 1), put here
// because the north one is not in a place the door lists can give. Their state
// is the one of the doors outdoors
static const uint16 kRoomDoorPos[2] = { 14 * 64 + 24, 58 * 64 + 46 };

// The one of the room in memory: savestates may have it as it was before, with
// the north door a row lower
static int RoomDoorPos(int k) {
  return dung_door_tilemap_address[k] >> 1;
}

// Open, a door is the way out of any cave of the game; the north one is upside
// down
static void DrawOpenDoor(int k) {
  const uint16 *src = SrcPtr(0x26f6);
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++)
      dung_bg2[RoomDoorPos(k) + j * 64 + i] = k ? src[i * 4 + j] : src[i * 4 + 3 - j] ^ 0x8000;
}

void HdCave_AfterRoomDraw(void) {
  if (dungeon_room_index != kHdCave_Room)
    return;
  DrawWalls();
  for (int k = 0; k < 2; k++) {
    dung_door_direction[k] = k;  // north, south
    dung_door_tilemap_address[k] = kRoomDoorPos[k] * 2;
    door_type_and_slot[k] = k << 8 | kDoorType_BreakableWall;
    dung_door_opened &= ~kUpperBitmasks[k];
    dung_door_opened_incl_adjacent &= ~kUpperBitmasks[k];
    if (DoorOpen(kNorth + k)) {
      dung_door_opened |= kUpperBitmasks[k];
      dung_door_opened_incl_adjacent |= kUpperBitmasks[k];
    }
  }
  dung_cur_door_idx = 4;
  if (DoorOpen(kNorth))
    DrawOpenDoor(0);
  else
    DrawDoorToTileMap_North(0, 0);
  if (DoorOpen(kSouth))
    DrawOpenDoor(1);
  else
    DrawDoorToTileMap_South(1, 1);
}

// Open, they lead outdoors and not to a room next to this one: the south one
// as any cave entrance, in the north one Link just walks (HdCave_DungeonFrame)
void HdCave_DoorAttributes(void) {
  if (dungeon_room_index != kHdCave_Room)
    return;
  if (DoorOpen(kNorth)) {
    // up to where the rock above the door hides Link (HdCave_DungeonFrame). Its
    // sides are solid but in the innermost row, where Link walks along the whole
    // wall, as at the south door: solid there, they stopped him as he slid by.
    // In the opening, the tiles of the exits: he does not go in while he slides
    for (int j = -3; j < 4; j++)
      for (int i = 0; i < 4; i++)
        dung_bg2_attr_table[RoomDoorPos(0) + j * 64 + i] =
          (i != 1 && i != 2) ? j != 3 : (unsigned)j < 3 ? 0x8e : 0;
  }
  if (DoorOpen(kSouth)) {
    uint16 type = door_type_and_slot[1];
    door_type_and_slot[1] = 1 << 8 | kDoorType_EntranceCave;
    Dungeon_LoadSingleDoorAttribute(1);
    door_type_and_slot[1] = type;
  }
}

// ---------------------------------------------------------------- rupees

// Ten blue ones and a red one, each to be taken only once: a bit each in the
// save data of room 0xF6, empty in the game as this one. They start at the wall
// on the left: Link can go by along the right one without touching any
enum { kRupeesRoom = 0xf6 };
static const struct { uint16 x, y; uint8 type; } kRupees[] = {
  { 188, 204, 0xda },
  { 236, 276, 0xda }, { 253, 276, 0xda }, { 270, 276, 0xda },
  { 236, 296, 0xda }, { 253, 296, 0xdb }, { 270, 296, 0xda },
  { 236, 316, 0xda }, { 253, 316, 0xda }, { 270, 316, 0xda },
  { 316, 344, 0xda },
};

// From Dungeon_LoadSprites
void HdCave_LoadRupees(void) {
  if (dungeon_room_index2 != kHdCave_Room)
    return;
  sprite_where_in_room[kHdCave_Room] = save_dung_info[kRupeesRoom];
  for (int k = 0; k < countof(kRupees); k++) {
    uint8 src[3] = { kRupees[k].y >> 4, kRupees[k].x >> 4, kRupees[k].type };
    Dungeon_LoadSingleSprite(k, src);
    Sprite_SetX(k, kRoomX + kRupees[k].x);
    Sprite_SetY(k, kRoomY + kRupees[k].y);
  }
}

// From Sprite_HandleAbsorptionByPlayer
void HdCave_RupeeTaken(int k) {
  if (player_is_indoors && dungeon_room_index == kHdCave_Room && sprite_N[k] < countof(kRupees) &&
      sprite_type[k] == kRupees[sprite_N[k]].type)
    save_dung_info[kRupeesRoom] |= 1 << sprite_N[k];
}

// ---------------------------------------------------------------- way in

typedef struct CaveEntrance {
  uint16 scroll_x, scroll_y, x, y, cam_x, cam_y;
  uint8 bounds[8], quadrant2, doorway, facing;
} CaveEntrance;
// The view has Link in the middle (scroll = his place - 0x78, 0x77; cam =
// scroll + 0x7f, 0x77), as far as the edges of the room let it
static const CaveEntrance kEntrance[3] = {
  { 0 },
  // north door: Link comes from the top exit, facing down, his head at the outer
  // edge of the wall as his feet are at the south door
  { kRoomX + 0x50, kRoomY + 0x1, kRoomX + 0xc8, kRoomY + 0x70, 0xcf, 0x78,
    { 0x1e, 0x1e, 0x1e, 0x1f, 0xe, 0xe, 0xe, 0xf }, 0x00, 1, 2 },
  // south door: as the caves of the game with the door at the bottom right
  { kRoomX + 0x100, kRoomY + 0x110, kRoomX + 0x178, kRoomY + 0x1d8, 0x17f, 0x187,
    { 0x1f, 0x1e, 0x1f, 0x1f, 0xf, 0xe, 0xf, 0xf }, 0x12, 1, 0 },
};

// After Dungeon_LoadEntrance has read the entrance the cave starts from
void HdCave_OverrideEntrance(void) {
  if (which_entrance != kTemplateEntrance || g_cave_door < kNorth || g_cave_door > kSouth) {
    g_cave_door = 0;
    return;
  }
  const CaveEntrance *e = &kEntrance[g_cave_door];
  dungeon_room_index = dungeon_room_index2 = kHdCave_Room;
  BG1VOFS_copy = BG2VOFS_copy = BG1VOFS_copy2 = BG2VOFS_copy2 = e->scroll_y;
  BG1HOFS_copy = BG2HOFS_copy = BG1HOFS_copy2 = BG2HOFS_copy2 = e->scroll_x;
  link_y_coord = e->y;
  link_x_coord = e->x;
  camera_y_coord_scroll_low = e->cam_y;
  camera_y_coord_scroll_hi = camera_y_coord_scroll_low + 2;
  camera_x_coord_scroll_low = e->cam_x;
  camera_x_coord_scroll_hi = camera_x_coord_scroll_low + 2;
  room_bounds_y.a0 = e->bounds[0] << 8;
  room_bounds_y.b0 = e->bounds[1] << 8;
  room_bounds_y.a1 = e->bounds[2] << 8 | 0x10;
  room_bounds_y.b1 = e->bounds[3] << 8 | 0x10;
  room_bounds_x.a0 = e->bounds[4] << 8;
  room_bounds_x.b0 = e->bounds[5] << 8;
  room_bounds_x.a1 = e->bounds[6] << 8;
  room_bounds_x.b1 = e->bounds[7] << 8;
  link_direction_facing = e->facing;
  is_standing_in_doorway = e->doorway;
  link_is_on_lower_level = link_is_on_lower_level_mirror = 0;
  quadrant_fullsize_x = quadrant_fullsize_y = 2;
  link_quadrant_x = e->quadrant2 >> 4;
  link_quadrant_y = e->quadrant2 & 0xf;
}

enum { kCliffFoot = 0x387 };  // map16 of the game at the south door

static uint16 DoorTile(int door, bool open, int i) {
  if (door == kNorth)
    return kMap16_CaveDoor + (open ? 2 : 0) + i;
  // closed, the cracked rock is all in the middle one
  return open ? kMap16_CaveSouth + i : i == 1 ? kMap16_CaveSouth + 3 : kCliffFoot;
}

static uint16 DoorPos(int door) {
  return kDoorOw[door].row * 64 + kDoorOw[door].col;
}

// Left and top of the door in the world
static uint16 DoorX(int door) {
  return ((kDoorOw[door].area & 7) << 9) + kDoorOw[door].col * 16 + kDoorOw[door].dx;
}

static uint16 DoorY(int door) {
  return ((kDoorOw[door].area >> 3) << 9) + kDoorOw[door].row * 16;
}

// The open doorway is on the map of the area (whatever the option says now)
static bool DoorShown(int door) {
  return !player_is_indoors && overworld_screen_index == kDoorOw[door].area &&
         dung_bg2[DoorPos(door)] == DoorTile(door, true, 0);
}

// From Overworld_BombTile, a point in the world
bool HdCave_Bomb(uint16 x, uint16 y) {
  int door = overworld_screen_index == kNorthArea ? kNorth : overworld_screen_index == kSouthArea ? kSouth : 0;
  if (!door || dung_bg2[DoorPos(door) + 1] != DoorTile(door, false, 1) ||
      (uint16)(x - DoorX(door)) >= 32 || (uint16)(y - DoorY(door)) >= 16)
    return false;
  OpenDoor(door);
  HdCave_OverworldTiles(true);
  sound_effect_2 = 0x1b;  // secret found
  return true;
}

bool HdCave_LinkAt(void) {
  return player_is_indoors ? dungeon_room_index == kHdCave_Room :
         overworld_screen_index == kNorthArea || overworld_screen_index == kSouthArea;
}

// As CanEnterWithTagalong: nobody to protect
static bool CanEnter(void) {
  uint8 t = follower_indicator;
  return follower_dropped || (link_pose_for_item != 1 && (t == 0 || t == 5 || t == 14 || t == 1));
}

// From Overworld_UseEntrance. As at the bombed holes of the game, Link goes in
// when he is nearly all inside: walking up, with his head past the top of the
// hole; walking down, with only his head still out of the rock below it
bool HdCave_TryEnter(void) {
  g_cave_door = 0;
  int door = link_direction_facing == 2 ? kNorth : link_direction_facing == 0 ? kSouth : 0;
  if (!door || !DoorShown(door))
    return false;
  int x = link_x_coord + 8 - DoorX(door);
  int y = link_y_coord - DoorY(door);
  if (x < 0 || x >= 32 || (door == kNorth ? y < 0 || y >= 16 : y < -23 || y > -8))
    return false;
  if (!CanEnter())
    return false;
  g_cave_door = door;
  which_entrance = kTemplateEntrance;
  link_auxiliary_state = 0;
  link_incapacitated_timer = 0;
  main_module_index = 15;
  saved_module_for_menu = 6;
  submodule_index = 0;
  subsubmodule_index = 0;
  return true;
}

// Link goes in by the north door: Module0F_SpotlightClose has him walk down
// instead of up, with the same slow step
bool HdCave_WalkDown(void) {
  return main_module_index == 15 && !player_is_indoors && g_cave_door == kNorth;
}

// ---------------------------------------------------------------- way out

// Top exit, as at the doors at the bottom of the rooms: Link walks on until only
// his feet are out of the rock, then he is out of sight and the circle closes
void HdCave_DungeonFrame(void) {
  if (dungeon_room_index != kHdCave_Room || main_module_index != 7 || submodule_index != 0)
    return;
  for (int k = 0; k < 2; k++) {
    if ((dung_door_opened & kUpperBitmasks[k]) && !DoorOpen(kNorth + k)) {
      OpenDoor(kNorth + k);  // opened from inside
      HdCave_DoorAttributes();
      DrawOpenDoor(k);
      Dungeon_PrepOverlayDma_nextPrep(0, RoomDoorPos(k) * 2);
      nmi_copy_packets_flag = 1;
    }
  }
  // savestates made in the room when the north door had other tiles
  if (DoorOpen(kNorth) && dung_bg2_attr_table[RoomDoorPos(0) + 1] != 0x8e)
    HdCave_DoorAttributes();
  int lx = link_x_coord - kRoomX, ly = link_y_coord - kRoomY - (RoomDoorPos(0) >> 6) * 8;
  if (DoorOpen(kNorth) && link_direction_facing == 0 && ly < -0xe && lx >= 0xb8 && lx <= 0xd8) {
    link_y_coord -= ly + 0x12;  // just hidden: the circle closes around him, on the door
    Dung_HandleExitToOverworld();
  }
}

// What the game keeps when Link goes in by each door (RAM 0xC140-0xC171, read
// with a test build): on the way out it is put back as if he had come in by
// the door he leaves from
static const uint8 kExitCache[3][0x32] = {
  { 0 },
  {
    0x16, 0x00, 0x16, 0x00, 0x1e, 0x05, 0x42, 0x0c, 0xbd, 0x05, 0xc8, 0x0c, 0x16, 0x00, 0x08, 0x09,
    0x89, 0x05, 0xd3, 0x0c, 0x00, 0x04, 0x1e, 0x05, 0x00, 0x0c, 0x00, 0x0d, 0x20, 0x03, 0x00, 0x06,
    0x00, 0x0b, 0x00, 0x0e, 0x00, 0x20, 0x29, 0x0d, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xfe, 0xff,
    0x02, 0x00,
  },
  {
    0x1e, 0x00, 0x16, 0x00, 0x00, 0x06, 0x9a, 0x0d, 0x18, 0x06, 0x20, 0x0e, 0x1e, 0x00, 0x34, 0x00,
    0x6e, 0x06, 0x2b, 0x0e, 0x00, 0x06, 0x1e, 0x09, 0x00, 0x0c, 0x00, 0x0f, 0x20, 0x05, 0x00, 0x0a,
    0x00, 0x0b, 0x00, 0x10, 0x00, 0x20, 0x25, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x00,
    0xfa, 0xff,
  },
};
static bool s_leaving_north;

bool HdCave_PrepareExit(void) {
  s_leaving_north = false;
  g_cave_door = 0;
  if (dungeon_room_index != kHdCave_Room)
    return false;
  s_leaving_north = link_y_coord - kRoomY < 0x100;
  memcpy(g_ram + 0xc140, kExitCache[s_leaving_north ? kNorth : kSouth], 0x32);
  return true;
}

void HdCave_AfterExit(void) {
  if (!s_leaving_north)
    return;
  s_leaving_north = false;
  // out of sight behind the rock below the opening, facing up: from there he
  // walks out of it (Module09_0B_WalkFromExiting_FacingUp)
  g_cave_door = kNorth;
  link_x_coord = DoorX(kNorth) + 8;
  link_y_coord = DoorY(kNorth) + 16;
  WORD(link_direction_facing) = 0;
}

// Pixels Link walks when the circle opens: 16 at the doors of the game, where
// his feet are already at the hole. Here they have to cross it
int HdCave_StepsOut(void) {
  return g_cave_door == kNorth ? 35 : 16;
}

// ---------------------------------------------------------------- outdoors

static void SetTile(uint16 p, uint16 t, bool live) {
  if (dung_bg2[p] == t)
    return;
  if (live)
    Overworld_DrawMap16_Persist(p * 2, t), nmi_load_bg_from_vram = 1;
  else
    dung_bg2[p] = t;
}

enum { kGrass = 0x34 };  // map16 of the game below the north door

void HdCave_OverworldTiles(bool live) {
  if (overworld_screen_index != kNorthArea && overworld_screen_index != kSouthArea)
    return;
  int door = overworld_screen_index == kNorthArea ? kNorth : kSouth;
  if (!Overworld_LakeClearingOn() && !g_cave_door)
    return;
  uint16 p = DoorPos(door);
  for (int i = 0; i < kDoorOw[door].n; i++) {
    SetTile(p + i, DoorTile(door, DoorOpen(door), i), live);
    // the rock starts in the row above, and stays there when the hole is open.
    // The row further up goes in front of Link (map16 0xdc -> 0xdd), as at the
    // bombed holes of the game: he starts from behind it when he comes out
    if (door == kSouth) {
      SetTile(p - 64 + i, kMap16_CaveTop + (i != 1), live);
      SetTile(p - 128 + i, 0xdd, live);
    }
    // the edge below the north hole: in front of Link when he is in the hole or
    // above it, and he can go under it if he can enter; behind him, and solid,
    // when he is on the ground below
    else
      SetTile(p + 64 + i, kMap16_CaveLip + i + (!DoorOpen(door) ? 6 : g_cave_door != kNorth && link_y_coord >= DoorY(door) + 16 ? 0 : CanEnter() ? 4 : 2), live);
    // the grass below hides his feet while he comes out
    if (door == kNorth && dung_bg2[p + 128 + i] == (g_cave_door == kNorth ? kGrass : kMap16_CaveGrass) + i)
      SetTile(p + 128 + i, (g_cave_door == kNorth ? kMap16_CaveGrass : kGrass) + i, live);
  }
}

// From Module09_00_PlayerControl: Link has come out
void HdCave_PlayerControl(void) {
  g_cave_door = 0;
  HdCave_OverworldTiles(true);
}

// ---------------------------------------------------------------- graphics

// The graphics of the two areas have neither the cracked rock nor the hole of
// the bombable walls. They go in 8x8 chars that no area around uses, only
// while the area is drawn, as the planks of Overworld_GbaBridgeChars: on the
// screen (HdCave_CharsBeforeRender) and in its image for the continuous world
// (hd_world.c, which puts the VRAM back). South: the ones of the game, from
// their own sheets, whose colours are also in the palette of this cliff.
// North: the same door as the south one, upside down (that cliff is seen from
// behind, with its foot at the top) and in the browns of that cliff; the hole is
// a little darker than the cliff (kHdCave_DarkColor), itself almost black.
// The tile attributes go with the char: all these are solid but
// 0x84, 0xac, 0x1ab, 0x1bb and 0x1ef (all dark, of the game)
enum { kNumChr = 4, kSheetA = 0x51, kSheetB = 0x4e };  // chars 0x100-0x13f and 0x140-0x17f
static const uint16 kTopChr[2] = { 0x1ad, 0x1ae }, kTopSrc[2] = { 0x166, 0x167 };  // south, rock above the door
static const uint16 kNorthChr[6] = { 0x23, 0xf6, 0x1a1, 0x1a4, 0x1b1, 0x1bd };
static const uint16 kSouthChr[kNumChr] = { 0x49, 0xd6, 0xe6, 0xea };
enum { kSouthHoleChr = 0x84 };
static const uint16 kNorthHoleChr[3] = { 0xac, 0x1ab, 0x1bb };  // where Link walks; not from 0x1c0 on, animated
static const uint16 kRockSrc[kNumChr] = { 0x176, 0x177, 0x106, 0x107 };  // top, then bottom
static const uint16 kHoleSrc[3] = { 0x14e, 0x15e, 0x17e };  // top outer, bottom outer, bottom inner
// The south door, 4 x 3 chars from the row above it, 0 = plain cliff
static const uint16 kNorthSrc[2][3][4] = {
  { { 0, 0x166, 0x167, 0 }, { 0, 0x176, 0x177, 0 }, { 0, 0x106, 0x107, 0 } },  // closed
  { { 0, 0x166 }, { 0x14e, 0x1ef }, { 0x15e, 0x17e } },  // open, the right half is mirrored
};
// Upside down, the rock above the hole falls on the row of chars that hides Link
// (kMap16_CaveLip); only its first rows fit there, before the edge of the cliff
enum { kNorthRows = 20 };
static const uint16 kNorthCliff[3][2] = { { 0x80, 0x81 }, { 0x90, 0x91 }, { 0x4c, 0x4c } };
enum { kCliff = 0xff };
static uint16 *CaveChar(Ppu *ppu, uint16 chr) {
  return &ppu->vram[(ppu->bgLayer[1].tileAdr + chr * 16) & 0x7fff];
}

static void SetPixel(uint16 *d, int p, int v) {
  int row = p >> 3, bit = 7 - (p & 7);
  for (int b = 0; b < 4; b++) {
    uint16 *w = &d[row + (b >> 1) * 8], m = 1 << (bit + (b & 1) * 8);
    *w = (v >> b & 1) ? *w | m : *w & ~m;
  }
}

static int GetPixel(const uint16 *s, int x, int y) {
  int bit = 7 - x;
  return (s[y] >> bit & 1) | (s[y] >> (bit + 8) & 1) << 1 | (s[y + 8] >> bit & 1) << 2 | (s[y + 8] >> (bit + 8) & 1) << 3;
}

// Pixel of char src of the bombable walls
static int SheetPixel(uint16 src, int x, int y) {
  static uint8 s_sheet[2][0x1000];
  static bool s_loaded;
  if (!s_loaded) {
    Decomp_bg(s_sheet[0], kSheetA);
    Decomp_bg(s_sheet[1], kSheetB);
    s_loaded = true;
  }
  if (src == 0x1ef)  // all dark, in every area
    return 1;
  const uint8 *s = &s_sheet[src >= 0x140][(src & 0x3f) * 24];
  int bit = 7 - x;
  return (s[y * 2] >> bit & 1) | (s[y * 2 + 1] >> bit & 1) << 1 | (s[16 + y] >> bit & 1) << 2;
}

static void SheetChar(uint16 *d, uint16 src) {
  for (int p = 0; p < 64; p++)
    SetPixel(d, p, SheetPixel(src, p & 7, p >> 3));
}

// Char at column cx, row cy (in chars) of the north door
static void NorthChar(Ppu *ppu, uint16 chr, bool open, int cx, int cy) {
  static const uint8 kTones[8] = { 8, 8, 1, 2, 2, 5, kCliff, 3 };  // 8 = kHdCave_DarkColor
  uint16 *d = CaveChar(ppu, chr);
  const uint16 *cliff = CaveChar(ppu, kNorthCliff[cy][cx & 1]);
  for (int p = 0; p < 64; p++) {
    int x = p & 7, y = p >> 3, v = kCliff, sy = 23 - (cy * 8 + y);
    uint16 src = cy * 8 + y < kNorthRows ? kNorthSrc[open][sy >> 3][cx] : 0;
    if (src) {
      int s = SheetPixel(src, x, sy & 7);
      v = s == 4 && cx == 0 ? kCliff : kTones[s];  // the light rock around the hole
    }
    if (v == kCliff)
      v = GetPixel(cliff, (cx & 1) && cy == 2 ? 7 - x : x, y);
    SetPixel(d, p, v);
  }
}

static void DoorChars(Ppu *ppu, int door) {
  bool open = DoorOpen(door);
  if (door == kNorth) {
    if (!open) {
      for (int i = 0; i < 6; i++)
        NorthChar(ppu, kNorthChr[i], open, 1 + i / 3, i % 3);
      return;
    }
    for (int i = 0; i < 3; i++) {
      NorthChar(ppu, kNorthChr[i], open, 0, i);
      NorthChar(ppu, kNorthHoleChr[i], open, 1, i);
    }
    NorthChar(ppu, kNorthChr[3], open, 1, 2);  // as the last one, but solid
    return;
  }
  for (int i = 0; i < 2; i++)
    SheetChar(CaveChar(ppu, kTopChr[i]), kTopSrc[i]);
  if (open) {
    for (int i = 0; i < 3; i++)
      SheetChar(CaveChar(ppu, i == 2 ? kSouthHoleChr : kSouthChr[i]), kHoleSrc[i]);
  } else {
    for (int i = 0; i < kNumChr; i++)
      SheetChar(CaveChar(ppu, kSouthChr[i]), kRockSrc[i]);
  }
}

// The doors on the map in memory, one bit each
static int DoorsOnMap(void) {
  int door = overworld_screen_index == kNorthArea ? kNorth : overworld_screen_index == kSouthArea ? kSouth : 0;
  uint16 t = door ? dung_bg2[DoorPos(door) + 1] : 0;  // the map16 that is of the door also when it is closed
  return t >= kMap16_CaveDoor && t < kMap16_CaveEnd ? door : 0;
}

void HdCave_Chars(Ppu *ppu) {
  int door = DoorsOnMap();
  if (door)
    DoorChars(ppu, door);
}

static const uint16 kSavedChr[] = {
  0x23, 0xf6, 0x1a1, 0x1a4, 0x1b1, 0x1bd, 0xac, 0x1ab, 0x1bb,  // north
  0x49, 0xd6, 0xe6, 0xea, 0x1ad, 0x1ae, 0x84,  // south
};
static uint16 s_chars_saved[countof(kSavedChr)][16];
static bool s_chars_in;

// The colours of the game leave this one unused (its tiles have 3 bits): the
// first of the palette, that of the dark rock, darker
uint16 HdCave_DarkColor(uint16 rock) {
  uint16 c = 0;
  for (int k = 0; k < 15; k += 5)
    c |= IntMax((rock >> k & 31) - 3, 0) << k;
  return c;
}

// Around the drawing of the lines, once the palette is the one drawn (fades,
// mirror warp); for the other readers of the colours, HdFx_RealBg
static uint16 s_dark_saved;
static int s_doors;  // doors seen since Link is outdoors (HdCave_CharsBeforeRender)

void HdCave_ColorBeforeLines(Ppu *ppu) {
  s_dark_saved = ppu->cgram[kHdCave_DarkColor];
  if (s_chars_in)
    ppu->cgram[kHdCave_DarkColor] = HdCave_DarkColor(ppu->cgram[kHdCave_RockColor]);
}

void HdCave_ColorAfterLines(Ppu *ppu) {
  if (s_chars_in)
    ppu->cgram[kHdCave_DarkColor] = s_dark_saved;
}

void HdCave_CharsBeforeRender(Ppu *ppu) {
  s_chars_in = false;
  if (player_is_indoors || ppu->mode != 1) {
    s_doors = 0;
    return;
  }
  // In the scroll to the next area the door of the one left is still on the
  // screen, but the map and the graphics are already the new ones
  if (main_module_index == 9 && submodule_index == 0)
    s_doors = 0;
  s_doors |= DoorsOnMap();
  if (!s_doors)
    return;
  for (int i = 0; i < countof(kSavedChr); i++)
    memcpy(s_chars_saved[i], CaveChar(ppu, kSavedChr[i]), 32);
  if (s_doors & kNorth)
    DoorChars(ppu, kNorth);
  if (s_doors & kSouth)
    DoorChars(ppu, kSouth);
  s_chars_in = true;
}

void HdCave_CharsAfterRender(Ppu *ppu) {
  if (!s_chars_in)
    return;
  s_chars_in = false;
  for (int i = 0; i < countof(kSavedChr); i++)
    memcpy(CaveChar(ppu, kSavedChr[i]), s_chars_saved[i], 32);
}

// Palette 2 (0x0800) and 3 (0x0c00, the ground of area 0x1e), 0x2000 in front
// of Link, 0x4000 mirrored
void HdCave_MakeMap16(uint16 *table) {
  static const uint16 kTiles[20][4] = {
    { 0x0880, 0x0823, 0x0890, 0x08f6 }, { 0x09a4, 0x0881, 0x09b1, 0x0891 },  // north, closed
    { 0x0823, 0x08ac, 0x08f6, 0x09ab }, { 0x48ac, 0x4823, 0x49ab, 0x48f6 },  // north, open
    { 0x2840, 0x2841, 0x29ad, 0x29ae }, { 0x2840, 0x2841, 0x2850, 0x2851 },  // above the south one: middle, sides
    { 0x0860, 0x0849, 0x0cb0, 0x0cd6 }, { 0x09ef, 0x49ef, 0x0c84, 0x4c84 }, { 0x4849, 0x0861, 0x4cd6, 0x0cb1 },  // south, open
    { 0x0849, 0x08d6, 0x0ce6, 0x0cea },  // south, closed
    { 0x09a1, 0x09a4, 0x087d, 0x087d }, { 0x49a4, 0x49a1, 0x087d, 0x087d },  // below the north one, behind Link
    { 0x29a1, 0x29a4, 0x287d, 0x287d }, { 0x69a4, 0x69a1, 0x287d, 0x287d },  // in front of him
    { 0x29a1, 0x29bb, 0x287d, 0x287d }, { 0x69bb, 0x69a1, 0x287d, 0x287d },  // and he goes under it
    { 0x084c, 0x09a1, 0x087d, 0x087d }, { 0x09bd, 0x484c, 0x087d, 0x087d },  // closed
    { 0x28aa, 0x28aa, 0x28aa, 0x28aa }, { 0x28aa, 0x28aa, 0x288b, 0x688b },  // kGrass, in front of Link
  };
  memcpy(table + kMap16_CaveDoor * 4, kTiles, sizeof(kTiles));
}

// Map16 of the game with the same attribute
uint16 HdCave_Map16Attr(uint16 m16) {
  return m16 < kMap16_CaveDoor || m16 >= kMap16_CaveEnd ? m16 : m16 >= kMap16_CaveGrass ? m16 - kMap16_CaveGrass + kGrass : m16 >= kMap16_CaveLip ? 0x233 : m16 == kMap16_CaveTop || m16 == kMap16_CaveTop + 1 ? 0x783 :
         m16 == kMap16_CaveSouth + 3 || m16 < kMap16_CaveDoor + 2 ? 0x785 : 0xdb4;
}

// Rewind only (zelda_rtl.c Rewind_FrameIO): the door Link goes out of
void HdCave_RewindIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(s_leaving_north)
#undef F
}

// Rewind only (zelda_rtl.c Rewind_DrawIO): the doors on the screen
void HdCave_RewindDrawIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(s_doors)
#undef F
}
