// Palace of the Four Swords (FourSwordsPalace), the extra dungeon of the GBA
// version. The GBA puts it in rooms that the SNES leaves empty (no data, no
// entrance) and stores each room as an already drawn tile map plus the
// interactive objects; the doors are kept in a list of their own, in the
// SNES format. Here the same numbers are given to the game when it loads a
// room: header, objects and doors, sprites, then the tile map replaces what
// the objects drew (hd_fspalace_data.h, generated). Texts are ours.
//
// Entrance: entrance 0x85, a dark doorway in the north wall of the Pyramid
// (area 0x5B), made of map16 0xA25/0xA26 that the SNES already has. Its data
// is that of the entrance of the Eastern Palace moved to room 0x88, as on
// GBA: tile set 8, no dungeon index, music of the Dark World dungeons.
// Leaving, Link is put back where he went in, as when leaving a house.
#include <string.h>
#include "hd_fspalace.h"
#include "zelda_rtl.h"
#include "variables.h"
#include "config.h"
#include "assets.h"
#include "load_gfx.h"
#include "dungeon.h"
#include "sprite.h"
#include "sprite_main.h"
#include "misc.h"
#include "ancilla.h"
#include "player_oam.h"
#include "player.h"
#include "hd_fx.h"
#include "hd_world.h"
#include "hd_chime.h"
#include "hd_fsending.h"

typedef struct FsRoom {
  uint16 room;
  const uint8 *header;   // 14 bytes, SNES format
  const uint8 *layout;   // objects and doors, SNES format
  const uint16 *doors;   // the same doors, ending with 0xFFFF
  const uint8 *sprites;  // SNES format
  const uint8 *secrets;  // what is under the pots, SNES format
  const uint16 *bg2;     // tile maps, run-length coded
  int n2;
  const uint16 *bg1;
  int n1;
} FsRoom;

#include "hd_fspalace_data.h"

enum {
  kHallRoom = 0x88,
  kMusicDarkDungeon = 22,
};

static const uint8 kPalaceRooms[13] = { 0x69, 0x78, 0x79, 0x88, 0x8a, 0x9a, 0xad, 0xbd, 0xcd, 0xdd, 0xe9, 0xec, 0xfc };

// room is in the list (the room numbers of the bytes in it)
static bool InList(const uint8 *list, size_t n, int room) {
  return room >= 0 && room <= 0xff && memchr(list, room, n) != NULL;
}

// Link in one of the rooms of the palace (the SNES leaves them empty and
// without entrances: he can only be there through the palace)
bool FsPalace_LinkInside(void) {
  return player_is_indoors && InList(kPalaceRooms, sizeof(kPalaceRooms), dungeon_room_index);
}

// The option cannot be off while Link is inside the palace: a quick save made
// there and loaded with the option off (an ini that does not have it yet)
// left him in the empty rooms of the SNES
// The same on the Pyramid while its doorway is drawn (a quick save or Resume
// made there with the option on): it goes when the area is loaded again
static bool FsPalace_DoorwayShown(void) {
  return !player_is_indoors && overworld_screen_index == kFsPalace_DoorArea &&
         dung_bg2[XY(kFsPalace_DoorX, kFsPalace_DoorY)] == 0xa25;
}

// And while Link comes out of the palace on the Pyramid with the option off
// (turned off in the menu or the launcher while he was inside): until the
// doorway is drawn again, or he would come out of the wall
static bool s_leaving_palace;

bool FsPalace_On(void) {
  return g_config.four_swords_palace || FsPalace_LinkInside() || FsPalace_DoorwayShown() ||
         (s_leaving_palace && !player_is_indoors && overworld_screen_index == kFsPalace_DoorArea);
}

// The doorway is drawn: FsPalace_DoorwayShown takes over
void FsPalace_DoorwayDrawn(void) {
  s_leaving_palace = false;
}

int FsPalace_Entrance(uint16 pos) {
  // As at the doorway of the Pyramid fairy: Link goes in once his head is
  // under the wall above the doorway (pos is taken at y + 7), and only from
  // the left half, that is with Link within 8 pixels of the middle
  uint16 at = ((kFsPalace_DoorY - 1) * 64 + kFsPalace_DoorX) * 2;
  if (!FsPalace_On() || overworld_area_index != kFsPalace_DoorArea || pos != at)
    return -1;
  return kFsPalace_Entrance;
}

uint8 FsPalace_EntranceMusic(int i) {
  return i == kFsPalace_Entrance ? kMusicDarkDungeon : kEntranceData_musicTrack[i];
}

// Same fields as Dungeon_LoadEntrance reads from the entrance tables
bool FsPalace_LoadEntrance(int i) {
  if (i != kFsPalace_Entrance)
    return false;
  // the entrance of the Eastern Palace (0x08) in room 0x88: Link at the
  // bottom door of a room two quadrants wide and two high
  static const uint8 kRelCoords[8] = { 0x11, 0x10, 0x11, 0x11, 0x10, 0x10, 0x10, 0x11 };
  const uint16 base_x = (kHallRoom & 0xf) << 9, base_y = (kHallRoom & 0x1f0) << 5;
  dungeon_room_index = dungeon_room_index2 = kHallRoom;
  BG1VOFS_copy = BG2VOFS_copy = BG1VOFS_copy2 = BG2VOFS_copy2 = base_y + 272;
  BG1HOFS_copy = BG2HOFS_copy = BG1HOFS_copy2 = BG2HOFS_copy2 = base_x + 128;
  if (WORD(sram_progress_indicator)) {
    link_y_coord = base_y + 472;
    link_x_coord = base_x + 248;
  }
  camera_y_coord_scroll_low = 391;
  camera_y_coord_scroll_hi = camera_y_coord_scroll_low + 2;
  camera_x_coord_scroll_low = 255;
  camera_x_coord_scroll_hi = camera_x_coord_scroll_low + 2;
  tilemap_location_calc_mask = 0x1f8;
  ow_entrance_value = 0;
  big_rock_starting_address = 0;
  up_down_scroll_target = 0;
  up_down_scroll_target_end = 0x110;
  left_right_scroll_target = 0;
  left_right_scroll_target_end = 0x100;
  room_bounds_y.a0 = kRelCoords[0] << 8;
  room_bounds_y.b0 = kRelCoords[1] << 8;
  room_bounds_y.a1 = kRelCoords[2] << 8 | 0x10;
  room_bounds_y.b1 = kRelCoords[3] << 8 | 0x10;
  room_bounds_x.a0 = kRelCoords[4] << 8;
  room_bounds_x.b0 = kRelCoords[5] << 8;
  room_bounds_x.a1 = kRelCoords[6] << 8;
  room_bounds_x.b1 = kRelCoords[7] << 8;
  link_direction_facing = 0;
  main_tile_theme_index = 8;
  queued_music_control = ZeldaGetEntranceMusicTrack(i);
  dung_cur_floor = 0;
  BYTE(cur_palace_index_x2) = 0xff;  // no dungeon map, keys or compass yet
  is_standing_in_doorway = 1;
  link_is_on_lower_level = 0;
  link_is_on_lower_level_mirror = 0;
  quadrant_fullsize_x = 2;  // double_x, double_y
  quadrant_fullsize_y = 2;
  link_quadrant_x = 0;      // lower left
  link_quadrant_y = 2;
  return true;
}

// The palace has no dungeon number (cur_palace_index_x2 0xFF, as houses):
// the mirror, allowed only with one, still takes Link back to its entrance
// (the game reloads which_entrance, FsPalace_LoadEntrance)
bool FsPalace_MirrorWorks(void) {
  return which_entrance == kFsPalace_Entrance && FsPalace_IsRoom(dungeon_room_index);
}

// Not tied to the option: turned off from the menu while Link is inside, he
// still has to get out (room 0x88 has no exit data). No room of the palace
// has any
// The rooms are checked without FsPalace_On: LoadOverworldFromDungeon has
// already cleared player_is_indoors, so with the option off FsPalace_LinkInside
// no longer kept it on and Link came out at a random exit
bool FsPalace_ExitLikeHouse(void) {
  s_leaving_palace = InList(kPalaceRooms, sizeof(kPalaceRooms), dungeon_room_index);
  return s_leaving_palace;
}

bool FsPalace_IsRoom(int room) {
  return FsPalace_On() && InList(kPalaceRooms, sizeof(kPalaceRooms), room);
}

// The rooms of the palace with their data
static const FsRoom *RoomData(int room) {
  if (!FsPalace_On())
    return NULL;
  for (int i = 0; i < (int)countof(kFsRooms); i++)
    if (kFsRooms[i].room == room)
      return &kFsRooms[i];
  return NULL;
}

// Link is in room 'room' of the palace (the only rule for the rooms with
// something of their own: a boss, the guardian, the current...)
static bool InRoom(int room) {
  return dungeon_room_index == room && RoomData(room) != NULL;
}

// Contact damage of class v (low nibble of the bump damage)
static void SetBump(int k, int v) {
  sprite_bump_damage[k] = (sprite_bump_damage[k] & 0xf0) | v;
}

// Colors of OBJ palette entries at..at+n-1, in the shown and in the aux
// buffer, uploaded only when they change
static void SetObjColors(int at, const uint16 *c, int n) {
  if (!memcmp(main_palette_buffer + at, c, n * 2))
    return;
  memcpy(main_palette_buffer + at, c, n * 2);
  memcpy(aux_palette_buffer + at, c, n * 2);
  flag_update_cgram_in_nmi++;
}

// A sprite of this type is in the room, other than the one in slot except
static bool SpritePresent(int type, int except) {
  for (int j = 0; j < 16; j++)
    if (j != except && sprite_state[j] && sprite_type[j] == type)
      return true;
  return false;
}

const uint8 *FsPalace_Header(int room, const uint8 *p) {
  const FsRoom *r = RoomData(room);
  return r ? r->header : p;
}

// The stairs that come out in the south edge of the pit of room 0xE9: tiles
// of the lower layer and attributes of both layers (0x1D the steps), as the
// GBA writes them (tile position, value)
static const uint16 kE9StairTiles[22][2] = {
  { 0x0b8e, 0x887d }, { 0x0b8f, 0x887e }, { 0x0b90, 0xc87e }, { 0x0b91, 0xc87d },
  { 0x0bce, 0x886d }, { 0x0bcf, 0x886e }, { 0x0bd0, 0xc86e }, { 0x0bd1, 0xc86d },
  { 0x0c0e, 0x885d }, { 0x0c0f, 0x885e }, { 0x0c10, 0xc85e }, { 0x0c11, 0xc85d },
  { 0x0c4e, 0x884d }, { 0x0c4f, 0x884e }, { 0x0c50, 0xc84e }, { 0x0c51, 0xc84d },
  { 0x0c8d, 0x08e1 }, { 0x0c8e, 0x0cee }, { 0x0c8f, 0x0cef }, { 0x0c90, 0x0cee },
  { 0x0c91, 0x0cef }, { 0x0c92, 0x08e1 },
};
static const uint16 kE9StairAttrs[26][2] = {
  { 0x0b8e, 0x02 }, { 0x0b91, 0x02 }, { 0x0bce, 0x02 }, { 0x0bcf, 0x1d }, { 0x0bd0, 0x1d },
  { 0x0bd1, 0x02 }, { 0x0c0f, 0x1d }, { 0x0c10, 0x1d }, { 0x0c4e, 0x02 }, { 0x0c4f, 0x00 },
  { 0x0c50, 0x00 }, { 0x0c51, 0x02 }, { 0x0c8e, 0x00 }, { 0x0c8f, 0x00 }, { 0x0c90, 0x00 },
  { 0x0c91, 0x00 },
  { 0x1b8e, 0x02 }, { 0x1b8f, 0x00 }, { 0x1b90, 0x00 }, { 0x1b91, 0x02 }, { 0x1bce, 0x01 },
  { 0x1bcf, 0x1d }, { 0x1bd0, 0x1d }, { 0x1bd1, 0x01 }, { 0x1c0f, 0x1d }, { 0x1c10, 0x1d },
};

static void ShowE9Stairs(void) {
  uint16 *dst = &vram_upload_data[vram_upload_offset >> 1];
  for (int i = 0; i < (int)countof(kE9StairTiles); i++) {
    uint16 pos = kE9StairTiles[i][0], tile = kE9StairTiles[i][1];
    dung_bg2[pos] = tile;
    *dst++ = Dungeon_MapVramAddr(pos);
    *dst++ = 0x100;  // one tile
    *dst++ = tile;
  }
  *dst = 0xffff;
  vram_upload_offset += countof(kE9StairTiles) * 6;
  nmi_load_bg_from_vram = 1;
  for (int i = 0; i < (int)countof(kE9StairAttrs); i++)
    dung_bg2_attr_table[kE9StairAttrs[i][0]] = (uint8)kE9StairAttrs[i][1];
}

// Room tag 0x40 of the GBA (room 0xE9): once no enemy is left in the west
// half of the room (even high byte of x), the jingle of a solved room and
// the stairs out of the pit, and the tag is done. The GBA counts the sprites
// as Sprite_CheckIfRoomIsClear does, only those of that half. The GBA plays
// the jingle also when the half was already cleared on an earlier visit (its
// enemies stay dead), e.g. arriving from the east stairs: here, as the SNES
// does with shutters already open, the stairs then come back without it
static bool s_west_half_enemies_seen;

static void TagWestHalfCleared(int k) {
  for (int i = 15; i >= 0; i--)
    if (sprite_state[i] && !(sprite_flags4[i] & 0x40) && !(sprite_x_hi[i] & 1)) {
      s_west_half_enemies_seen = true;
      return;
    }
  if (!Sprite_CheckIfOverlordsClear()) {
    s_west_half_enemies_seen = true;
    return;
  }
  if (s_west_half_enemies_seen)
    sound_effect_2 = 0x1b;
  dung_hdr_tag[k] = 0;
  if (dungeon_room_index == 0xe9)
    ShowE9Stairs();
}

// RoomTag_CheckForPressedSwitch of the SNES counts both the floor switches
// (attribute 0x23) and the star tiles (0x3A, 0x3B). Room 0xBD has both, so
// the GBA splits them: its tag 0x41 looks only at the star tiles, its tag
// 0x42 only at the floor switches. Same test otherwise: the four tiles
// around Link, the one below must match
static bool PressedSwitch(bool stars, uint8 *y_out) {
  static const int8 kSteps[4] = { 0, 64, -63, 64 };
  word_7E04B6 = 0;
  if (flag_is_link_immobilized || link_auxiliary_state)
    return false;
  int p = RoomTag_GetTilemapCoords();
  for (int i = 0; i < 4; i++) {
    p += kSteps[i];
    uint16 t = WORD(dung_bg2_attr_table[p]);
    if (stars ? (t == 0x3a3a || t == 0x3b3b) : t == 0x2323) {
      if (t != WORD(dung_bg2_attr_table[p + 64]))
        return false;
      *y_out = (t == 0x3b3b);
      word_7E04B6 = p;
      return true;
    }
  }
  return false;
}

// Tag 0x41: Dung_TagRoutine_Func2 with the star tiles only and the two
// overlays the GBA adds, 0x13 and 0x14 (FsPalace_Overlay)
static void TagStarTiles(void) {
  uint8 yv, av = 0x13;
  if (!dung_overlay_to_load)
    dung_overlay_to_load = av;
  if (PressedSwitch(true, &yv) && (av += yv) != dung_overlay_to_load) {
    dung_overlay_to_load = av;
    dung_load_ptr_offs = 0;
    subsubmodule_index = 0;
    sound_effect_2 = 0x1b;
    submodule_index = 3;
    byte_7E04BC ^= 1;
    Dungeon_RestoreStarTileChr();
  }
}

// Tag 0x42: RoomTag_SwitchTrigger_HoldDoor with the floor switches only (in
// room 0xBD the one under a pot)
static void TagHoldDoor(void) {
  uint16 v;
  uint8 tmp;
  for (int i = 0; i != dung_index_of_torches_start; i += 2) {
    if (dung_replacement_tile_state[i >> 1] == 5) {
      v = related_to_trapdoors_somehow;
      if (v != 0xffff)
        goto shortcut;
      break;
    }
  }
  v = !dung_flag_somaria_block_switch && !dung_flag_statechange_waterpuzzle && !PressedSwitch(false, &tmp);
shortcut:
  if (v != dung_flag_trapdoors_down) {
    dung_flag_trapdoors_down = v;
    dung_cur_door_pos = 0;
    door_animation_step_indicator = 0;
    if (v == 0)
      sound_effect_2 = 0x25;
    submodule_index = 5;
  }
}

// The room tags the GBA adds after the 64 of the SNES
void FsPalace_RoomTag(int k) {
  if (!RoomData(dungeon_room_index))
    return;
  switch (dung_hdr_tag[k]) {
  case 0x40: TagWestHalfCleared(k); break;
  case 0x41: TagStarTiles(); break;
  case 0x42: TagHoldDoor(); break;
  }
}

// Overlays 0x13 and 0x14 (room 0xBD): the GBA has two more than the SNES
const uint8 *FsPalace_Overlay(int i) {
  if (!RoomData(dungeon_room_index))
    return NULL;
  return i == 0x13 ? kFsOverlay13 : i == 0x14 ? kFsOverlay14 : NULL;
}

// In room 0xBD the star tiles under a block of the Cane of Somaria do not
// count as a floor switch (SomariaBlock_CheckForSwitch of the GBA): only
// Link turns them
bool FsPalace_StarIsSwitch(void) {
  return !InRoom(0xbd);
}

// What is under the pots
const uint8 *FsPalace_Secrets(int room, const uint8 *p) {
  const FsRoom *r = RoomData(room);
  return r ? r->secrets : p;
}

const uint8 *FsPalace_RoomLayout(int room, const uint8 *p) {
  const FsRoom *r = RoomData(room);
  return r ? r->layout : p;
}

const uint16 *FsPalace_DoorInfo(int room, const uint16 *p) {
  const FsRoom *r = RoomData(room);
  return r ? r->doors : p;
}

// Sprites the SNES does not have (0xF5, 0xF6, 0xF8) are not in the lists
const uint8 *FsPalace_Sprites(int room, const uint8 *p) {
  const FsRoom *r = RoomData(room);
  s_west_half_enemies_seen = false;  // a room is being loaded
  return r ? r->sprites : p;
}

// GBA door type 0x3A (0x46 here, the SNES warp door): it leads to the room in
// byte 12 (west, south) or 13 (east, north) of the header. West and east the
// SNES game does it already (tile attribute 0x89); north and south, attribute
// 0x88, here. Link and the camera are moved as if Link were leaving the room
// next to the one he goes to: the usual scrolling then takes him there.
bool FsPalace_WarpDoor(bool north) {
  if (!RoomData(dungeon_room_index) || link_tile_below != 0x88)
    return false;
  uint8 from = dungeon_room_index, dest = dung_hdr_travel_destinations[north ? 4 : 3];
  uint8 next = north ? dest + 16 : dest - 16;
  uint16 dx = (((next & 15) - (from & 15)) * 2) << 8, dy = (((next >> 4) - (from >> 4)) * 2) << 8;
  dungeon_room_index = dest;
  dungeon_room_index2 = dungeon_room_index_prev = next;
  link_x_coord += dx, link_y_coord += dy;
  BG2HOFS_copy2 += dx, BG2VOFS_copy2 += dy;
  room_bounds_x.a0 += dx, room_bounds_x.b0 += dx, room_bounds_x.a1 += dx, room_bounds_x.b1 += dx;
  room_bounds_y.a0 += dy, room_bounds_y.b0 += dy, room_bounds_y.a1 += dy, room_bounds_y.b1 += dy;
  for (int i = 0; i < 20; i++) {
    tagalong_x_hi[i] += dx >> 8;
    tagalong_y_hi[i] += dy >> 8;
  }
  Dungeon_ShiftSpritesWithLink((int16)dx, (int16)dy);  // (sprite.c)
  HdFx_WarpShift((int16)dx, (int16)dy);
  return true;
}

// The SNES keeps warp doors (type 0x46) on the lower layer and writes their
// passage attributes (0x88 north-south, 0x89 west-east) in its half of the
// table; the GBA rooms draw them on the upper layer, where Link walks
void FsPalace_AfterDoorAttributes(void) {
  if (!RoomData(dungeon_room_index))
    return;
  for (int i = 0; i < 0x1000; i++) {
    uint8 a = dung_bg2_attr_table[0x1000 + i];
    if (a == 0x88 || a == 0x89)
      dung_bg2_attr_table[i] = a;
  }
  // In-room stairs (objects 0x1B-0x1D): the SNES writes the walls beside the
  // top two rows only in the lower half of the table, the GBA in the upper
  // half too, where the floor next to them would otherwise let Link fall
  int n = dung_num_stairs_1 ? dung_num_stairs_1 : dung_num_stairs_2 ? dung_num_stairs_2 : dung_num_stairs_wet;
  for (int i = 0; i < n; i += 2) {
    int j = dung_stairs_table_2[i >> 1];
    for (int y = 0; y < 2; y++)
      dung_bg2_attr_table[j + XY(0, y)] = dung_bg2_attr_table[j + XY(3, y)] = 0x02;
  }
}

// Coming out of a warp door (attribute 0x88/0x89) the SNES walks Link 0x40
// pixels into the room; the GBA leaves him on the door frame, 0x28 pixels
// in, as after a normal door (measured going west into room 0xBD)
bool FsPalace_WarpDoorLanding(void) {
  return RoomData(dungeon_room_index) != NULL;
}

// Rooms whose pits hurt Link and put him back where he came in, as the SNES
// table of such rooms: the GBA adds four of the palace to it (its pits and
// the crumbled floor of 0x79 lead nowhere)
bool FsPalace_PitsHurt(int room) {
  static const uint8 kRooms[] = { 0xbd, 0xfc, 0x79, 0x9a };
  return RoomData(room) && InList(kRooms, sizeof(kRooms), room);
}

int FsPalace_TeleportHalfY(void) {
  return RoomData(dungeon_room_index) ? (link_y_coord >> 8) & 1 : 0;
}

static void Unpack(uint16 *dst, const uint16 *rle, int n) {
  int o = 0;
  for (int i = 0; i + 1 < n && o < 64 * 64; i += 2)
    for (int k = 0; k < rle[i] && o < 64 * 64; k++)
      dst[o++] = rle[i + 1];
}

void FsPalace_AfterRoomDraw(void) {
  const FsRoom *m = RoomData(dungeon_room_index);
  if (!m)
    return;
  Unpack(dung_bg2, m->bg2, m->n2);
  if (m->header[0] & 1) {
    // A dark room: the upper map of the GBA is the light cone of the lantern,
    // with its tiles stored flipped in the GBA video memory. Drawn as the
    // SNES does for its dark rooms (object 0x2A of subtype 3, four cones on
    // empty tiles)
    for (int i = 0; i < 64 * 64; i++)
      dung_bg1[i] = 0x1ec;
    RoomDraw_SingleLampCone(0x514, 0x16dc);
    RoomDraw_SingleLampCone(0x554, 0x17f6);
    RoomDraw_SingleLampCone(0x1514, 0x1914);
    RoomDraw_SingleLampCone(0x1554, 0x1a2a);
  } else {
    Unpack(dung_bg1, m->bg1, m->n1);
  }
  // the pushable blocks, drawn before the map covered them: again over it,
  // keeping its tiles as those under each block
  Dungeon_RedrawPushableBlocks();
  // The GBA maps have the doors drawn as they always look; the shutters and
  // the locked doors change with the room (open as Link comes in, closed
  // until the boss is defeated...): drawn again over the map, each in its
  // slot of the door list
  uint8 idx = dung_cur_door_idx;
  for (int i = 0; m->doors[i] != 0xffff; i++) {
    uint8 t = m->doors[i] >> 8;
    if (t == kDoorType_ShuttersTwoWay || t == kDoorType_SmallKeyDoor || t == kDoorType_1E ||
        t == kDoorType_36 || t == kDoorType_38 || t == kDoorType_Shutter ||
        t == kDoorType_ShutterTrapUR || t == kDoorType_ShutterTrapDL) {
      dung_cur_door_idx = i * 2;
      RoomData_DrawObject_Door(m->doors[i]);
    }
  }
  dung_cur_door_idx = idx;
}

// Tile sets of the GBA rooms: the GBA uses graphics sheets of the SNES plus
// two new ones for the fourth sheet, 115 and 116 after the 115 of the SNES
// (0-114). They are put together from tiles of SNES sheets, as on GBA (of
// sheet 116, that of room 0x8A, only its floor)
const uint8 *FsPalace_AuxTileset(int i, const uint8 *p) {
  static const uint8 kAux[2][4] = { { 12, 0, 37, kFsPalace_Sheet115 }, { 12, 0, 37, kFsPalace_Sheet116 } };
  if (!FsPalace_On() || (i != 0x15 && i != 0x16))
    return p;
  return kAux[i - 0x15];
}

// The inside of a 3bpp tile (from row and column 2) all in the color of its
// pixel (2, 2): the frame of a square without the marks it has inside
static void ClearInside(uint8 *t) {
  int c = (t[4] >> 5 & 1) | (t[5] >> 5 & 1) << 1 | (t[18] >> 5 & 1) << 2;
  for (int y = 2; y < 8; y++) {
    t[y * 2] = (t[y * 2] & 0xc0) | (c & 1 ? 0x3f : 0);
    t[y * 2 + 1] = (t[y * 2 + 1] & 0xc0) | (c & 2 ? 0x3f : 0);
    t[16 + y] = (t[16 + y] & 0xc0) | (c & 4 ? 0x3f : 0);
  }
}

// Gives the color indices of a 3bpp tile the colors of map: planes 0 and 1
// interleaved in the first 16 bytes, plane 2 in the last 8
static void MapColors(uint8 *t, const uint8 *map) {
  for (int y = 0; y < 8; y++) {
    uint8 p0 = 0, p1 = 0, p2 = 0;
    for (int x = 0; x < 8; x++) {
      int s = 7 - x;
      int v = map[(t[y * 2] >> s & 1) | (t[y * 2 + 1] >> s & 1) << 1 | (t[16 + y] >> s & 1) << 2];
      p0 |= (v & 1) << s, p1 |= (v >> 1 & 1) << s, p2 |= (v >> 2 & 1) << s;
    }
    t[y * 2] = p0, t[y * 2 + 1] = p1, t[16 + y] = p2;
  }
}

// Adds n to the color indices (not 0) of a 3bpp tile
static void AddToColors(uint8 *t, int n) {
  uint8 map[8] = { 0 };
  for (int v = 1; v < 8; v++)
    map[v] = (v + n) & 7;
  MapColors(t, map);
}

static const uint8 (*SheetTable(int gfx))[5] {
  return gfx == kFsPalace_Sheet116 ? kFsSheet116 : kFsSheet115;
}

// Sheets 115 and 116 of the GBA
int FsPalace_DecompSheet(uint8 *dst, int gfx) {
  static uint8 sheet[0x600];
  const uint8 (*tab)[5] = SheetTable(gfx);
  int last = -1;
  memset(dst, 0, 0x600);
  for (int i = 0; i < 64; i++) {
    int from = tab[i][0];
    if (from == 0xff)
      continue;  // a tile the SNES does not have: left empty
    if (from != last)
      Decomp_bg(sheet, last = from);
    uint8 *t = dst + i * 24;
    memcpy(t, sheet + tab[i][1] * 24, 24);  // 3bpp: 24 bytes a tile
    if (tab[i][2] == kFsClearInside)
      ClearInside(t);
    else if (tab[i][2])
      AddToColors(t, tab[i][2]);
    if (tab[i][4])
      MapColors(t, kFsColorMaps[tab[i][4]]);
  }
  return 0x600;
}

// After the 3bpp -> 4bpp expansion of sheet 115 (4bpp tiles of 32 bytes: plane
// 3 in the odd bytes of the second half): the SNES loads the fourth sheet in
// the low half of the palette, the GBA keeps some of its tiles in the high
// half (kFsSheet115[i][3] = mask of the 3-bit colors that get 8 added)
void FsPalace_SheetHighColors(uint8 *dst, int gfx) {
  if (gfx != kFsPalace_Sheet115 && gfx != kFsPalace_Sheet116)
    return;
  const uint8 (*tab)[5] = SheetTable(gfx);
  for (int i = 0; i < 64; i++, dst += 32) {
    int mask = tab[i][3];
    if (!mask)
      continue;
    for (int y = 0; y < 8; y++) {
      uint8 p0 = dst[y * 2], p1 = dst[y * 2 + 1], p2 = dst[16 + y * 2], p3 = 0;
      for (int s = 0; s < 8; s++) {
        int v = (p0 >> s & 1) | (p1 >> s & 1) << 1 | (p2 >> s & 1) << 2;
        if (mask >> v & 1)
          p3 |= 1 << s;
      }
      dst[16 + y * 2 + 1] = p3;
    }
  }
}

const uint8 *FsPalace_SpriteTileset(int i, const uint8 *p) {
  if (!FsPalace_On() || i < 0x40 + 0x2c || i > 0x40 + 0x33)
    return p;
  return kFsSpriteSets[i - (0x40 + 0x2c)];
}

const uint8 *FsPalace_AuxAttrs(int i) {
  // the SNES table stops at tile set 0x14: the GBA adds 0x15 and 0x16
  if (i == 0x15 || i == 0x16)
    return kFsAuxAttrs[i - 0x15];
  return &kDungAttrsForTile[kDungAttrsForTile_Offs[i]];
}

const DungPalInfo *FsPalace_PalInfo(int i, const DungPalInfo *p) {
  return i >= 0x29 && i <= 0x2b ? &kFsPalInfos[i - 0x29] : p;
}

// main palettes 17 and 18: pal0 34 and 36 in the palette entries
const uint16 *FsPalace_MainPalette(int i, const uint16 *p) {
  return i == 17 || i == 18 ? kFsMainPals[i - 17] : p;
}

// The current of effect 8 is slowed while the first torch of the room burns
static bool CurrentSlowed(void) {
  return dung_torch_timers[0] != 0;
}

// Pixels a frame the water of effect 8 runs south (Link is pushed as much),
// 0 in the other rooms: the HD water's surface runs with it (hd_water.c)
float FsPalace_CurrentSpeed(void) {
  if (!player_is_indoors || dung_hdr_collision_2 != 8)
    return 0;
  return CurrentSlowed() ? 0.5f : 2.0f;
}

// Frames between two steps of the animated tiles (misc.c): in the room of
// the current the GBA steps the water every 3 frames (9 elsewhere), at the
// usual pace while the torch slows the current down
int FsPalace_TileAnimTime(int t) {
  if (!player_is_indoors || dung_hdr_collision_2 != 8 || CurrentSlowed())
    return t;
  return 3;
}

// Effect 8 of the GBA, in room 0xDD: the water pushes Link south, 2 pixels a
// frame, half a pixel a frame while the first torch of the room burns (the
// room has none on GBA: the slow current is never seen there)
bool FsPalace_LayerEffect(int effect) {
  if (effect != 8)
    return false;
  if (CurrentSlowed()) {
    int t;
    dung_some_subpixel[1] = t = dung_some_subpixel[1] + 0x80;
    dung_floor_y_vel = t >> 8;
  } else {
    dung_floor_y_vel = 2;
  }
  return true;
}

// The colors are loaded in the buffer that dark rooms fade to; lit rooms of
// the SNES never change palette, so in the palace they are copied to the
// shown one: background rows 2-7 and the sprite colors of the room
void FsPalace_AfterTransitionPalette(void) {
  // Whenever the game fades the palette by itself it fades it towards the new
  // colors: copied now they were faded in twice (too bright, the wrong hue).
  // It does so with a warp tile and the spiral stairs, and in any transition
  // where the new room or the one left is dark (the same test as
  // DungeonTransition_RunFiltering): from dark 0xE9 to lit 0xBD, for one
  if (!RoomData(dungeon_room_index) || (dung_want_lights_out | dung_want_lights_out_copy) ||
      submodule_index == 0x15 || submodule_index == 0x0e)
    return;
  memcpy(main_palette_buffer + 0x20, aux_palette_buffer + 0x20, 0x60 * 2);
  memcpy(main_palette_buffer + 0x81, aux_palette_buffer + 0x81, 15 * 2);
  memcpy(main_palette_buffer + 0x91, aux_palette_buffer + 0x91, 7 * 2);  // FsPalace_RoomSpritePalettes
  memcpy(main_palette_buffer + 0xa1, aux_palette_buffer + 0xa1, 7 * 2);
  memcpy(main_palette_buffer + 0xd1, aux_palette_buffer + 0xd1, 7 * 2);
  memcpy(main_palette_buffer + 0xe1, aux_palette_buffer + 0xe1, 7 * 2);
  flag_update_cgram_in_nmi++;
}

// The GBA puts some sprites on the lower layer, where the water is (rollers,
// wall cannons and their balls in room 0xDD), and draws them over it. Here
// that layer is only added to the floor (sub screen): drawn with the low
// priority of the SNES they were hidden under the floor. The wall cannons
// slide along walls made of high priority tiles: they go over them.
// Only with a translucent upper layer (BG2 property 4, as in 0xDD): there
// the GBA puts that layer over the floor. With property 6 (0xBD, 0xE9) it
// is under the floor on GBA too, and the lower layer sprites go under the
// floor: the priority of the SNES
bool FsPalace_LowerLayerOverFloor(void) {
  return RoomData(dungeon_room_index) && !(TM_copy & 1) && dung_hdr_bg2_properties == 4;
}

static bool LowerLayerOverFloor(int floor) {
  return floor == 1 && FsPalace_LowerLayerOverFloor();
}

uint8 FsPalace_SpritePrio(int k, int floor, uint8 prio) {
  if (LowerLayerOverFloor(floor))
    return sprite_type[k] >= 0x66 && sprite_type[k] <= 0x69 ? 0x30 : 0x20;
  return prio;
}

// Effects of the lower layer (cannon smoke, the spark of a ball that hits a
// wall) are drawn over the water and the walls, as on GBA
uint8 FsPalace_EffectFlags(int floor, uint8 flags) {
  if (LowerLayerOverFloor(floor))
    return flags | 0x30;
  return flags;
}

// The torches of the GBA rooms, from its torch table (kFsTorches), set up as
// those of the SNES; slot 0xFFFF: their state is not kept in dung_torch_data
void FsPalace_AddTorches(void) {
  if (!RoomData(dungeon_room_index))
    return;
  for (int i = 0; kFsTorches[i] != 0xffff;) {
    uint16 room = kFsTorches[i++];
    for (; kFsTorches[i] != 0xffff; i++)
      if (room == dungeon_room_index)
        DrawObjects_LightableTorch(kFsTorches[i], 0xffff);
    i++;
  }
}

// The pushable blocks of the palace: the GBA puts them in the block table of
// the SNES, from entry 100 on (97-99 hold the blocks of its Ice Palace).
// Entries 99 on are unused there (a leftover copy of the torch data)
enum { kFsFirstBlock = 100 };

void FsPalace_ApplyMovableBlocks(void) {
  if (!FsPalace_On())
    return;
  for (int i = 0; i < (int)countof(kFsBlocks) / 2; i++) {
    movable_block_datas[kFsFirstBlock + i].room = kFsBlocks[i * 2];
    movable_block_datas[kFsFirstBlock + i].tilemap = kFsBlocks[i * 2 + 1];
  }
}

// Entries kFsFirstBlock on that hold blocks of the palace, 0 elsewhere
// (a game saved before the palace had its blocks, or entered with the option
// off: the entries still hold the leftover, set up now; a block that fell
// in a pit keeps the room it fell to, a room of the palace)
int FsPalace_NumMovableBlocks(void) {
  if (!RoomData(dungeon_room_index))
    return 0;
  if (!FsPalace_IsRoom(movable_block_datas[kFsFirstBlock].room))
    FsPalace_ApplyMovableBlocks();
  return kFsFirstBlock + (int)countof(kFsBlocks) / 2;
}

// Arrghus of room 0xCD, as the GBA code makes it from the SNES one (the GBA
// checks the room number in the code of Arrghus, of its puffs and of the
// Kyameron):
// - body: sprite palette 1 instead of 6 (red); puffs: Bari, tiles 0x22/0x23
//   of the first sprite sheet of the room (sheet 31) in two mirrored halves,
//   with a shadow (here in the colors of the SNES Bari, FsPalace_Sp6Colors);
// - four times the health, contact damage of class 7 for both;
// - after the fall Arrghus swims for 0xC0 frames leaving a Kyameron every 64
//   frames, then goes back to the middle of the top of the room and charges
//   at Link leaving one every 8 frames, until he hits a wall: then he swims
//   again. The Kyamerons (at most in slots 0-8) vanish after their burst.
static bool ArrghusVariant(void) {
  return InRoom(0xcd);
}

static bool MothulaVariant(void);

// The Like Likes of room 0xE9 (a GBA sprite) are Pikits here (user's choice):
// palette 6 of a Pikit is the second sprite palette of its area outdoors,
// number 5 there, while in this room it holds the colors of the Octoroks.
// The room gets those colors in palette 5, which none of its sprites use (the
// game loads it again in every room: Dungeon_HandleTranslucencyAndPalette)
enum { kPikitRoom = 0xe9, kPikitColors = 5 };

uint8 FsPalace_SpriteAux5(uint8 pal) {
  return InRoom(kPikitRoom) ? kPikitColors : pal;
}

// The guardian of the entrance hall (a GBA sprite of its own): the thief of
// the SNES in palette 1, standing still in front of the way in. As on GBA he
// asks for 20 rupees; once paid he lets Link through only after the end of
// the game (the GBA also wants the Four Swords adventure cleared, which this
// game does not have), then vanishes in a puff. He is there again every time
// Link comes in from the doorway, and gone if Link is already past him.
enum {
  kMsgGuardAsk = 410, kMsgGuardHeroesOnly = 411, kMsgGuardWelcome = 412, kMsgGuardNo = 413,
  kGuardPrice = 20,
  kGuardLoaded = 3,  // ai state of a guardian not yet run
};

static bool IsGuard(int k) {
  return sprite_type[k] == 0xc4 && InRoom(kHallRoom);
}

static bool GuardLetsPass(void) {
  return death_var2 != 0xffff;  // set by the ending
}

bool FsPalace_Guard(int k) {
  if (!IsGuard(k))
    return false;
  if (sprite_ai_state[k] == kGuardLoaded) {
    if ((int16)(Sprite_GetY(k) - link_y_coord) > 0) {
      sprite_state[k] = 0;
      return true;
    }
    sprite_ai_state[k] = 0;
  }
  // standing, looking straight at the doorway from the first frame on: the
  // GBA draws him always so, and turns only his body to Link
  sprite_graphics[k] = 2;
  sprite_head_dir[k] = 2;
  // the priority of the floor and behind Link when he stands in front, as
  // the people of the SNES (the thief is drawn over him)
  sprite_obj_prio[k] = sprite_obj_prio[k] & 0xcf | 0x20;
  Oam_AllocateDeferToPlayer(k);
  Thief_Draw(k);
  if (Sprite_ReturnIfInactive(k))
    return true;
  Sprite_BehaveAsBarrier(k);
  sprite_D[k] = Sprite_DirectionToFaceLink(k, NULL);
  switch (sprite_ai_state[k]) {
  case 0:
    if (Sprite_ShowSolicitedMessage(k, kMsgGuardAsk) & 0x100)
      sprite_ai_state[k] = 1;
    break;
  case 1:  // the answer: the rupees go first, then he decides
    sprite_ai_state[k] = 0;
    if (choice_in_multiselect_box || link_rupees_goal < kGuardPrice) {
      Sprite_ShowMessageUnconditional(kMsgGuardNo);
      break;
    }
    link_rupees_goal -= kGuardPrice;
    if (GuardLetsPass()) {
      Sprite_ShowMessageUnconditional(kMsgGuardWelcome);
      sprite_ai_state[k] = 2;
    } else {
      Sprite_ShowMessageUnconditional(kMsgGuardHeroesOnly);
    }
    break;
  case 2:
    Sprite_SpawnSuperficialBombBlast(k);
    sprite_state[k] = 0;
    break;
  }
  return true;
}

static void CopyProperties(int k);
static void CopyFinaleStart(int k);

void FsPalace_SpriteProperties(int k) {
  if (FsPalace_IsLinkCopy(k)) {
    CopyProperties(k);
    return;
  }
  if (IsGuard(k)) {
    // his own properties on GBA: no harm to Link, the hit box of the people
    // who talk (the thief has a smaller one: Link stopped before touching
    // him and could not talk), palette 1
    sprite_flags2[k] = 0xa2;
    sprite_flags3[k] = 3;
    sprite_flags4[k] = 7;
    sprite_flags5[k] = 0x80;
    sprite_health[k] = 3;
    sprite_bump_damage[k] = 0;
    sprite_defl_bits[k] = 0;
    sprite_oam_flags[k] = 3;
    sprite_ai_state[k] = kGuardLoaded;
    sprite_ignore_projectile[k]++;
    sprite_x_lo[k] += 8;  // in the middle of the way in, as on GBA
    return;
  }
  if (sprite_type[k] == 0xaa && FsPalace_SpriteAux5(0) == kPikitColors) {
    sprite_oam_flags[k] = (sprite_oam_flags[k] & ~0xe) | kPikitColors << 1;
    return;
  }
  if (sprite_type[k] == 0x88 && MothulaVariant()) {
    // as on GBA: four times the health, contact damage of class 7 (a copy
    // made while he circles is then given 1 health point)
    sprite_health[k] *= 4;
    SetBump(k, 7);
    return;
  }
  if (!ArrghusVariant() || (sprite_type[k] != 0x8c && sprite_type[k] != 0x8d))
    return;
  sprite_health[k] *= 4;
  SetBump(k, 7);
  if (sprite_type[k] == 0x8c) {
    sprite_oam_flags[k] = (sprite_oam_flags[k] & ~0xe) | 1 << 1;
  } else {
    sprite_flags2[k] = (sprite_flags2[k] & ~0x1f) | 4;  // 4 pieces and the shadow
    sprite_delay_aux1[k] = (GetRandomNumber() & 63) + 0x80;
  }
}

// One 16x16 piece as SpriteDraw_SingleLarge draws it, with the character
// chr (the GBA numbers its characters by its own VRAM: the variants of the
// palace give them converted) and the flip bits flip
static void DrawLarge(int k, uint8 chr, uint8 flip) {
  PrepOamCoordsRet info;
  if (Sprite_PrepOamCoordOrDoubleRet(k, &info))
    return;
  OamEnt *oam = GetOamCurPtr();
  oam->x = info.x;
  if (SpriteDraw_YVisible(info.y))
    SetOamHelper0(oam, info.x, info.y, chr, info.flags & 0x3f | flip, 2);
  bytewise_extended_oam[oam - oam_buf] = 2 | (info.x >= 256 ? 1 : 0);
  if (sprite_flags3[k] & 0x10)
    SpriteDraw_Shadow(k, &info);
}

// The puffs are drawn as the Bari (RedBari_Draw), which the GBA colors green
// with orange tentacles (sprite palette 6 of the room, aux palette 7). Here
// they have the colors of the SNES blue Bari (sprite palette 2): stuck to
// Arrghus they keep the orange tentacles (colors 3 and 4) of palette 6, which
// gets the body colors of the Bari; once away from him (pushed off, flashing,
// pulled by the Hookshot) they take palette 2, as the Bari
enum { kPuffPal = 6, kBariPal = 2 };
static const uint8 kBariBodyColors[3] = { 2, 6, 7 };

// Colors 1-15 of main sprite palette p (1-4) of the Light World, as the SNES
// loads them in every dungeon (Palette_Load_SpriteMain)
static const uint16 *MainSpritePal(int p) {
  return kPalette_MainSpr + (p - 1) * 15;
}

// The sprites of the palace take the main palettes of the Light World, as
// the SNES gives every dungeon; a few keep the Dark World colors of the GBA
// (user's choice), in the palettes they use: Agahnim's barrier (0x78), the
// guardian (0x88), the body of Arrghus (0xCD), the beam of Mothula (0xAD)
// in palette 1, Blind and his robe (0xEC) in palettes 1 and 2
static const struct { uint8 room, pals; } kDarkPalRooms[5] = {
  { 0x78, 1 << 1 }, { 0x88, 1 << 1 }, { 0xcd, 1 << 1 }, { 0xad, 1 << 1 }, { 0xec, 1 << 1 | 1 << 2 },
};
enum { kDarkSprites = 60 };

// Called with the room's sprite colors (Palette_Load_Sp6L): the game loads
// the main palettes only when Link comes in, so the room sets colors 1-7 of
// palettes 1 and 2 (9-15 are the same in both worlds, and the swords at the
// start of room 0x8A borrow them)
void FsPalace_RoomSpritePalettes(void) {
  if (!FsPalace_LinkInside())
    return;
  uint8 dark = 0;
  for (int i = 0; i < (int)countof(kDarkPalRooms); i++)
    if (InRoom(kDarkPalRooms[i].room))
      dark = kDarkPalRooms[i].pals;
  for (int p = 1; p <= 2; p++)
    memcpy(aux_palette_buffer + 0x80 + p * 16 + 1, MainSpritePal(p) + (dark >> p & 1 ? kDarkSprites : 0), 7 * 2);
}

const uint16 *FsPalace_Sp6Colors(const uint16 *p) {
  static uint16 c[7];
  if (!ArrghusVariant())
    return p;
  memcpy(c, p, sizeof(c));
  for (int i = 0; i < 3; i++)
    c[kBariBodyColors[i] - 1] = MainSpritePal(kBariPal)[kBariBodyColors[i] - 1];
  return c;
}

// A puff flashing away from Arrghus (state 2) is a Bari giving its shock:
// the electric light of the Bari (hd_light.c)
bool FsPalace_ArrghiElectric(int k) {
  return ArrghusVariant() && sprite_ai_state[k] == 2 && sprite_delay_aux2[k];
}

bool FsPalace_DrawArrghi(int k) {
  // frames 0 and 1: the helmet; frame 2, shown only while the puff flashes,
  // is the puff of sheet 31 (GBA character 0x46; the SNES 0x8E is another
  // graphic in this sprite set)
  static const DrawMultipleData kPuff[2][4] = {
    { {0, 0, 0x0022, 0}, {8, 0, 0x4022, 0}, {0, 8, 0x0032, 0}, {8, 8, 0x4032, 0} },
    { {0, 0, 0x0023, 0}, {8, 0, 0x4023, 0}, {0, 8, 0x0033, 0}, {8, 8, 0x4033, 0} },
  };
  if (!ArrghusVariant())
    return false;
  int pal = sprite_ai_state[k] || sprite_B[k] ? kBariPal : kPuffPal;  // B: on the Hookshot
  sprite_oam_flags[k] = (sprite_oam_flags[k] & ~0xe) | pal << 1;
  if (sprite_graphics[k] == 2) {
    DrawLarge(k, 0x26, 0);
    return true;
  }
  PrepOamCoordsRet info;
  Sprite_DrawMultiple(k, kPuff[sprite_graphics[k] & 1], 4, &info);
  SpriteDraw_Shadow(k, &info);
  return true;
}

// Frame of a puff: while it flashes (second timer) it changes from the
// helmet to the SNES puff every 2 frames, otherwise only the two helmets
void FsPalace_ArrghiGraphics(int k) {
  if (!ArrghusVariant())
    return;
  if (sprite_delay_aux2[k])
    sprite_graphics[k] = frame_counter >> 1 & 2;
  else if (sprite_graphics[k] == 2)
    sprite_graphics[k] = 0;
}

// A puff away from Arrghus (state 1, going back to him): when its first
// timer runs out it either waits again or flashes for 0x80 frames (state 2).
// As on GBA the first timer is set again every frame it is not zero
void FsPalace_ArrghiTimers(int k) {
  if (!ArrghusVariant() || !sprite_ai_state[k])
    return;
  if (sprite_ai_state[k] == 1 && !sprite_delay_aux1[k]) {
    if (GetRandomNumber() & 1) {
      sprite_delay_aux1[k] = (GetRandomNumber() & 63) + 0x80;
    } else {
      sprite_delay_aux2[k] = 0x80;
      sprite_ai_state[k] = 2;
    }
  } else if (!sprite_delay_aux2[k]) {
    sprite_delay_aux1[k] = (GetRandomNumber() & 63) + 0x80;
    sprite_ai_state[k] = 1;
  }
}

// Swimming speed after a fall or a wall: 32 both ways, one of the two
// doubled at random
void FsPalace_ArrghusSwimSpeed(int k) {
  sprite_x_vel[k] = sprite_y_vel[k] = 32;
  if (!ArrghusVariant())
    return;
  if (GetRandomNumber() & 1)
    sprite_x_vel[k] *= 2;
  else
    sprite_y_vel[k] *= 2;
}

static void SpawnKyameron(int k) {
  SpriteSpawnInfo info;
  int j = Sprite_SpawnDynamicallyEx(k, 0x9a, &info, 8);
  if (j < 0)
    return;
  Sprite_SetSpawnedCoordinates(j, &info);
  SpritePrep_Kyameron(j);  // it rises from where Arrghus is
  SetBump(j, 5);
}

bool FsPalace_ArrghusPhase2(int k) {
  if (!ArrghusVariant())
    return false;
  switch (sprite_ai_state[k]) {
  case 5:  // swim, then go to the top of the room
    if (sprite_delay_main[k] == 1) {
      sprite_delay_aux1[k] = 0xc0;
    } else if (!sprite_delay_main[k]) {
      sprite_flags3[k] = 0;
      Arrghus_Swim(k);
      if (!(frame_counter & 63))
        SpawnKyameron(k);
      if (!sprite_delay_aux1[k])
        sprite_ai_state[k] = 6;
    }
    break;
  case 6: {  // to the middle of the top of the room
    uint16 x = sprite_x_hi[k] << 8 | 0x7c, y = sprite_y_hi[k] << 8 | 0x30;
    ProjectSpeedRet pt = Sprite_ProjectSpeedTowardsLocation(k, x, y, 0x30);
    sprite_x_vel[k] = pt.x;
    sprite_y_vel[k] = pt.y;
    Arrghus_Swim(k);
    if ((uint16)(Sprite_GetX(k) - x) < 0x20 && (uint16)(Sprite_GetY(k) - y) < 0x20) {
      sprite_ai_state[k] = 7;
      sprite_delay_main[k] = 0x20;
    }
    break;
  }
  case 7:  // aim at Link, then charge until a wall
    if (sprite_delay_main[k] == 0x10) {
      ProjectSpeedRet pt = Sprite_ProjectSpeedTowardsLink(k, 0x40);
      sprite_x_vel[k] = pt.x;
      sprite_y_vel[k] = pt.y;
    } else if (!sprite_delay_main[k]) {
      Arrghus_Swim(k);
      if (!(frame_counter & 7))
        SpawnKyameron(k);
      if (sprite_wallcoll[k]) {
        sprite_ai_state[k] = 5;
        sprite_delay_aux1[k] = 0xc0;
        FsPalace_ArrghusSwimSpeed(k);
      }
    }
    break;
  default:
    return false;
  }
  return true;
}

// On GBA the Kyamerons of room 0xCD have OBJ priority 2 and Arrghus 1: the
// puddles stay under him. The SNES orders sprites only by OAM slot and
// Arrghus (slot 0) is drawn last: the Kyamerons take slots of region F,
// after those of region A
bool FsPalace_SpriteBelow(int k) {
  return sprite_type[k] == 0x9a && ArrghusVariant();
}

// Arrghus while his puffs are around him: the GBA draws each puff in two
// mirrored halves, 4 OAM pieces and the shadow (2 on the SNES); with the
// Hookshot too region A filled up and Arrghus, allocated after his puffs,
// started again at its first slot and was drawn over them. His body takes
// region B, after Link: on GBA he is under everything (OBJ priority 1)
bool FsPalace_SpriteLast(int k) {
  if (sprite_type[k] != 0x8c || !ArrghusVariant())
    return false;
  return SpritePresent(0x8d, -1);
}

void FsPalace_KyameronDispersed(int k) {
  if (ArrghusVariant())
    sprite_state[k] = 0;
}

// The sprite set of room 0xCD has no Kyameron sheet: there the GBA draws it
// with other characters of sheet 34 (same frames, same offsets)
bool FsPalace_DrawKyameron(int k) {
  static const uint8 kChars[12] = {0xca, 0xe8, 0xca, 0xe8, 0xc8, 0xe0, 0xe4, 0xe2, 0xe6, 0xe6, 0xe6, 0xe6};
  static const uint8 kOamFlags[12] = {0x40, 0, 0, 0, 0, 0, 0, 0, 0, 0x40, 0xc0, 0x80};
  static const DrawMultipleData kDmd[28] = {
    { 1,   8, 0x00f4, 0}, { 7,   8, 0x00f5, 0}, { 4,  -3, 0x00c6, 0}, { 0, -13, 0x80e2, 2},
    { 2,   8, 0x00f4, 0}, { 6,   8, 0x00f5, 0}, { 4,  -6, 0x00d6, 0}, { 0, -20, 0x00e2, 2},
    { 4,  -1, 0x00d6, 0}, { 0, -27, 0x00e2, 2}, { 0, -27, 0x00e2, 2}, { 0, -27, 0x00e2, 2},
    {-6,  -6, 0x01df, 0}, {14,  -6, 0x41df, 0}, {-6,  14, 0x81df, 0}, {14,  14, 0xc1df, 0},
    {-6,  -6, 0x00d6, 0}, {14,  -6, 0x40d6, 0}, {-6,  14, 0x80d6, 0}, {14,  14, 0xc0d6, 0},
    {-4,  -4, 0x018d, 0}, {12,  -4, 0x418d, 0}, {-4,  12, 0x818d, 0}, {12,  12, 0xc18d, 0},
    { 0,   0, 0x018d, 0}, { 8,   0, 0x418d, 0}, { 0,   8, 0x818d, 0}, { 8,   8, 0xc18d, 0},
  };
  if (!ArrghusVariant())
    return false;
  int j = sprite_graphics[k];
  if (j >= 12) {
    Sprite_DrawMultiple(k, &kDmd[(j - 12) * 4], 4, NULL);
    return true;
  }
  DrawLarge(k, kChars[j], kOamFlags[j]);
  return true;
}

// Helmasaur King of room 0x69, as the GBA code makes it from the SNES one
// (the GBA checks the room number in his code and in that of the arrows):
// - the colors of all his pieces are swapped (sprite palette bits 6: the
//   mask red, the body green), the bits of his mask palette 5;
// - four times the health, contact damage of class 7;
// - the health gives the state of the mask with a table of its own: broken
//   at 175, at 31 it grows back with three blasts around him (they move with
//   him), then breaks again;
// - from 31 down he runs as fast as without the mask; without the mask he
//   spits two Mini Helmasaurs instead of the fireball;
// - from 11 down an eye shows where the mask was (a character of his own
//   sheets): the sword bounces off him, only what Link shoots can hurt him.
static bool HelmasaurVariant(void) {
  return InRoom(0x69);
}

void FsPalace_HelmasaurPrep(int k) {
  if (!HelmasaurVariant())
    return;
  SetBump(k, 7);
  sprite_oam_flags[k] = (sprite_oam_flags[k] & 0xf1) | 6;
  sprite_health[k] *= 4;
}

// After the flags the SNES sets each frame from the mask
void FsPalace_HelmasaurFlags(int k) {
  if (!HelmasaurVariant())
    return;
  if (sprite_C[k] < 3)
    sprite_flags4[k] = 0x18;  // the mask grown back: as at the start
  else if (sprite_health[k] <= 11)
    sprite_defl_bits[k] |= 4;  // the sword bounces off
}

static bool HelmasaurEyeShown(int k) {
  return HelmasaurVariant() && sprite_health[k] <= 11;
}

// Health / 4 -> mask (0 whole ... 3 gone)
uint8 FsPalace_HelmasaurMask(int k, const uint8 *tab) {
  static const uint8 kMask[49] = {
    3, 3, 3, 2, 2, 1, 1, 0, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2, 2, 1, 1, 0,
  };
  int i = sprite_health[k] >> 2;
  if (!HelmasaurVariant())
    return tab[i];
  return kMask[i < 48 ? i : 48];
}

static const int8 kHelmasaurBlastX[3] = { 16, 0, -16 }, kHelmasaurBlastY[3] = { 0, 16, 0 };

// The blasts of the mask that grows back stay around him: each frame the
// bombs of the room (only these blasts: the mask that breaks clears the
// other sprites) are put back where they came out
void FsPalace_HelmasaurBlasts(int k) {
  if (!HelmasaurVariant())
    return;
  int n = 0;
  for (int j = 0; j < 16 && n < 3; j++) {
    if (!sprite_state[j] || sprite_type[j] != 0x4a)
      continue;
    Sprite_SetX(j, Sprite_GetX(k) + kHelmasaurBlastX[n]);
    Sprite_SetY(j, Sprite_GetY(k) + kHelmasaurBlastY[n]);
    sprite_z[j] = sprite_z[k];
    n++;
  }
}

// The mask has just grown back (stage 0 after another one): three blasts
// instead of the pieces the SNES throws. True if handled
bool FsPalace_HelmasaurMaskBack(int k) {
  if (!HelmasaurVariant() || sprite_C[k] != 0 || sprite_E[k] == 0)
    return false;
  for (int i = 0; i < 3; i++) {
    int j = Sprite_SpawnSuperficialBombBlast(k);
    if (j < 0)
      continue;
    Sprite_SetX(j, Sprite_GetX(j) + kHelmasaurBlastX[i]);
    Sprite_SetY(j, Sprite_GetY(j) + kHelmasaurBlastY[i]);
  }
  sprite_health[k] &= 0xfc;
  return true;
}

// Without the mask he opens his mouth to spit two Mini Helmasaurs (second
// timer at 0x40 and 0x20) and not the fireball. True if handled
bool FsPalace_HelmasaurSpit(int k) {
  if (!HelmasaurVariant() || sprite_E[k] != 3)
    return false;
  if (sprite_delay_aux2[k] != 0x40 && sprite_delay_aux2[k] != 0x20)
    return true;
  SpriteSpawnInfo info;
  int j = Sprite_SpawnDynamicallyEx(k, 0x13, &info, 13);
  if (j < 0)
    return true;
  Sprite_SetSpawnedCoordinates(j, &info);
  Sprite_SetY(j, info.r2_y + 28);
  sprite_D[j] = 0;
  sprite_oam_flags[j] = 9;
  sprite_bump_damage[j] = 6;
  sprite_flags5[j] &= 0xf0;  // no prize: they leave nothing behind
  SpritePrep_MiniHelmasaur(j);
  return true;
}

// He runs fast from 31 down, also with the mask
bool FsPalace_HelmasaurFast(int k) {
  return HelmasaurVariant() && sprite_health[k] <= 0x1f;
}

// The GBA remembers (sprite_B) that he went off at double speed, and then
// comes back in half the time too; the SNES looks at the mask instead.
// With the mask grown back and the fast run, the SNES rule made him come
// back twice as far as he went: he drifted to one side of the room
void FsPalace_HelmasaurRanFast(int k) {
  if (HelmasaurVariant())
    sprite_B[k] = 1;
}

bool FsPalace_HelmasaurBackFast(int k, bool snes) {
  return HelmasaurVariant() ? sprite_B[k] == 1 : snes;
}

uint8 FsPalace_HelmasaurDebrisFlags(uint8 flags) {
  return HelmasaurVariant() ? 11 : flags;
}

// The eye is that of Vitreous (sprite sheet 61, its 16x16 tile 0x26): the
// GBA puts it in the fourth sprite sheet of the room, in the same place,
// over four tiles the room does not use (characters 0x1E6/0x1E7/0x1F6/0x1F7)
static void LoadEyeTiles(void) {
  static uint8 tiles[2][64];
  static bool ready;
  if (!ready) {
    static uint8 sheet[0x600];
    Decomp_spr(sheet, 61);
    Do3To4Low16Bit(tiles[0], sheet + 0x26 * 24, 2);
    Do3To4Low16Bit(tiles[1], sheet + 0x36 * 24, 2);
    ready = true;
  }
  memcpy(&g_zenv.vram[0x4000 + 0x1e6 * 16], tiles[0], 64);
  memcpy(&g_zenv.vram[0x4000 + 0x1f6 * 16], tiles[1], 64);
}

// The eye, in the place of the mask (drawn over the body). True if drawn
bool FsPalace_HelmasaurEye(int k, PrepOamCoordsRet *info) {
  static const DrawMultipleData kEye = { 0, 8, 0x0be6, 2 };
  if (!HelmasaurEyeShown(k))
    return false;
  LoadEyeTiles();
  Sprite_DrawMultiple(k, &kEye, 1, info);
  oam_cur_ptr += 4, oam_ext_cur_ptr += 1;
  return true;
}

// What Link shoots (arrows, rods...) hurts him only once the eye shows
bool FsPalace_HelmasaurShielded(int k) {
  return HelmasaurVariant() && !HelmasaurEyeShown(k);
}

// Mothula of room 0xAD, as the GBA code makes it from the SNES one (the GBA
// checks the room number in the code of Mothula, of its beam and of the
// bees):
// - four times the health, contact damage of class 7;
// - risen, and whenever he is the only Mothula left while flying (the one
//   of the room, slot 0), he circles the middle of the arena for 0xFF
//   frames, faster and faster, without taking damage; at 0xB0 and 0x50 he
//   leaves a copy of himself (1 health point) that hovers, then flies about
//   as he does; at the end he swaps places with one of them at random;
// - a copy that is killed bursts into four bees that fly back to him after
//   0xD8 frames and vanish there;
// - he charges at Link when he is in the top of the arena, waits longer
//   before firing, fires two beams instead of three; for their first 16
//   frames the beams aim at Link, and they leave no trail;
// - one shadow piece instead of nine, and OAM places of his own (the SNES
//   draws him at a fixed place: the copies would cover each other).
static bool MothulaVariant(void) {
  return InRoom(0xad);
}

static void MothulaCircle(int k) {
  sprite_ai_state[k] = 4;
  sprite_delay_main[k] = 0xff;
}

bool FsPalace_MothulaRisen(int k) {
  if (!MothulaVariant())
    return false;
  MothulaCircle(k);
  return true;
}

// He flies about in the top of the arena: charge at Link
void FsPalace_MothulaHigh(int k) {
  if (MothulaVariant() && sprite_y_lo[k] <= 0x47)
    sprite_C[k] = 7;
}

uint8 FsPalace_MothulaBeamWait(uint8 t) {
  return MothulaVariant() ? 0x6f : t;
}

uint8 FsPalace_MothulaBeamTime(uint8 t) {
  return MothulaVariant() ? 0x50 : t;
}

bool FsPalace_MothulaTwoBeams(void) {
  return MothulaVariant();
}

static void SpawnMothulaCopy(int k) {
  SpriteSpawnInfo info;
  int j = Sprite_SpawnDynamically(k, 0x88, &info);
  if (j < 0)
    return;
  Sprite_SetSpawnedCoordinates(j, &info);
  sprite_ai_state[j] = 5;
  sprite_flags[j] &= ~2;  // not a boss: killed as a common enemy
  SetBump(j, 7);
  sprite_health[j] = 1;
  sprite_delay_main[j] = sprite_delay_main[k];
  sprite_delay_aux3[j] = 0x10;
  sprite_flags4[j] |= 0x40;  // the bees of Link leave it alone
}

// Swaps the place of Mothula with that of the n-th Mothula (n random, 0-2,
// counted from slot 0: maybe himself)
static void SwapWithCopy(int k) {
  int n = GetRandomNumber() % 3, c = 0;
  for (int j = 0; j < 16; j++) {
    if (sprite_type[j] != 0x88 || sprite_state[j] != 9 || c++ != n)
      continue;
    uint8 t;
    t = sprite_x_lo[j], sprite_x_lo[j] = sprite_x_lo[k], sprite_x_lo[k] = t;
    t = sprite_y_lo[j], sprite_y_lo[j] = sprite_y_lo[k], sprite_y_lo[k] = t;
    t = sprite_z[j], sprite_z[j] = sprite_z[k], sprite_z[k] = t;
    t = sprite_x_hi[j], sprite_x_hi[j] = sprite_x_hi[k], sprite_x_hi[k] = t;
    t = sprite_y_hi[j], sprite_y_hi[j] = sprite_y_hi[k], sprite_y_hi[k] = t;
  }
}

static void MothulaFly(int k) {
  sprite_G[k] = 0x80;
  sprite_ai_state[k] = 2;
  sprite_ignore_projectile[k] = 0;
  sprite_delay_main[k] = 0x40;
}

// Around the point 0x70, 0x90 of the arena: the speed towards it turned by
// a right angle, plus half of it while he is 0x28 pixels away or more
static void MothulaCircleMove(int k) {
  uint8 d = sprite_delay_main[k];
  uint8 vel = d < 0x20 ? 0x60 : d < 0x40 ? 0x50 : d < 0x80 ? 0x40 : 0x30;
  uint16 x = (sprite_x_hi[k] << 8) + 0x70, y = (sprite_y_hi[k] << 8) + 0x90;
  ProjectSpeedRet pt = Sprite_ProjectSpeedTowardsLocation(k, x, y, vel);
  int vy = (int8)pt.y, vx = (int8)pt.x;
  int xv = -vy, yv = vx;
  if ((int8)pt.ydiff + 0x28 > 0x4f || (int8)pt.xdiff + 0x28 > 0x4f) {
    yv += vy / 2;
    xv += vx / 2;
  }
  sprite_x_vel[k] = xv > 0x7f ? 0x7f : xv < -0x7f ? -0x7f : xv;
  sprite_y_vel[k] = yv > 0x7f ? 0x7f : yv < -0x7f ? -0x7f : yv;
  Sprite_MoveXY(k);
}

// Before the states of the SNES; true if the state is one of the GBA
bool FsPalace_Mothula(int k) {
  if (!MothulaVariant())
    return false;
  if (k == 0 && (sprite_ai_state[k] == 2 || sprite_ai_state[k] == 3)) {
    int n = 0;
    for (int j = 0; j < 16; j++)
      n += sprite_state[j] == 9 && sprite_type[j] == 0x88;
    if (n == 1)
      MothulaCircle(k);
  }
  if (sprite_ai_state[k] == 4) {  // circling
    sprite_delay_aux3[k] = 0x10;
    MothulaCircleMove(k);
    uint8 d = sprite_delay_main[k];
    if (d == 0x50 || d == 0xb0) {
      SpawnMothulaCopy(k);
    } else if (d == 0x10) {
      MothulaFly(k);
      sprite_x_vel[k] = sprite_y_vel[k] = 0;
      SwapWithCopy(k);
    }
  } else if (sprite_ai_state[k] == 5) {  // a copy, hovering
    sprite_delay_aux3[k] = 0x10;
    if (!sprite_delay_main[k])
      MothulaFly(k);
  } else {
    return false;
  }
  Mothula_FlapWings(k);
  return true;
}

// The SNES draws Mothula at a fixed OAM place; his copies need places of
// their own: region A, as the other sprites (region F reaches the places
// Link always takes, from 0x190: the third Mothula lost pieces there and
// his shadow flickered with Link's frames)
bool FsPalace_MothulaOam(void) {
  if (!MothulaVariant())
    return false;
  Oam_AllocateFromRegionA(0x24);
  return true;
}

bool FsPalace_MothulaShadow(PrepOamCoordsRet *info) {
  if (!MothulaVariant())
    return false;
  SetOamHelper0(GetOamCurPtr() + 8, info->x, info->y + 16, 0x6c, 0x24, 2);
  return true;
}

// A copy killed: a blast and four bees, no death animation
bool FsPalace_MothulaCopyKilled(int k) {
  static const int8 kBeeVel[8] = {15, 5, -5, -15, 20, 10, -10, -20};
  if (sprite_type[k] != 0x88 || (sprite_flags[k] & 2) || !MothulaVariant())
    return false;
  sprite_delay_main[k] = 9;
  sprite_hit_timer[k] = 0;
  for (int i = 0; i < 4; i++) {
    SpriteSpawnInfo info;
    int j = Sprite_SpawnDynamically(k, 0x79, &info);
    if (j < 0)
      continue;
    Sprite_SetSpawnedCoordinates(j, &info);
    sprite_ai_state[j] = 1;
    sprite_delay_main[j] = 0x40;
    sprite_A[j] = 0x20;
    sprite_delay_aux4[j] = 0x60;
    sprite_delay_aux1[j] = 0xd8;
    int8 v = kBeeVel[GetRandomNumber() & 7] / 4;
    sprite_x_vel[j] = sprite_y_vel[j] = v;
    SetBump(j, 5);
    sprite_defl_bits[j] &= ~2;
  }
  Sprite_SpawnSuperficialBombBlast(k);
  sprite_state[k] = 0;
  return true;
}

// Mothula, his copies and the bees fly over the walls of the arena: the
// highest sprite priority, or the walls of BG1 cover them
void FsPalace_FlyerOverWalls(int k) {
  if (MothulaVariant())
    sprite_obj_prio[k] |= 0x30;
}

// The bees of a copy fly back to Mothula (slot 0) and vanish there
bool FsPalace_BeeBack(int k) {
  if (!MothulaVariant() || sprite_delay_aux1[k])
    return false;
  uint16 x = Sprite_GetX(0), y = Sprite_GetY(0) - sprite_z[0];
  ProjectSpeedRet pt = Sprite_ProjectSpeedTowardsLocation(k, x, y, 0x18);
  sprite_y_vel[k] = pt.y;
  sprite_x_vel[k] = pt.x;
  if ((uint16)(Sprite_GetX(k) - x) < 0x18 && (uint16)(Sprite_GetY(k) - y) < 0x18) {
    sprite_state[k] = 0;
    return true;
  }
  return false;
}

// The beams aim at Link while their first timer runs, and leave no trail
bool FsPalace_MothulaBeam(int k) {
  if (!MothulaVariant())
    return false;
  if (sprite_delay_main[k]) {
    ProjectSpeedRet pt = Sprite_ProjectSpeedTowardsLink(k, (k & 7) + 0x10);
    sprite_x_vel[k] = pt.x;
    sprite_y_vel[k] = pt.y;
  }
  return true;
}

// Blind (0xCE) in room 0xEC, as the GBA changes him there:
// - no maiden to bring: Link's uncle sits in the room (sheet 81 of the
//   secret passage, in the first place of the sprite set), and he turns
//   into Blind once Link has talked to him (states 8-10, the uncle drawn as
//   in the passage without his sword); the shutters close and the boss
//   music starts then, not when Link comes in;
// - white robe (palettes 2 and 1 in place of 6 and 5);
// - each time he loses his head, as many heads as the heads lost so far
//   come out, one every 48 frames, and he has no head and takes no damage
//   while any of them flies about;
// - the heads go at half the speed, spit fireballs only after one of them
//   has hit him (one every 128 frames) and before that stop now and then;
// - the sword sends a head back: it bounces three times off the walls and
//   flies again; sent back into Blind it hurts him, and the sixth one kills
//   him. Counters in g_fs_blind: heads out, heads that hit him, heads left.
enum { kBlindRoom = 0xec, kMsgUncle = 409 };

// Blind set up as the variant: he stays it also while the room scrolls out
// (the room number is already the next one), or he showed as the maiden
static bool g_fs_blind_ours;

bool FsPalace_BlindVariant(void) {
  if (InRoom(kBlindRoom))
    return true;
  // not after loading a state elsewhere
  return g_fs_blind_ours && FsPalace_LinkInside() && SpritePresent(0xce, -1);
}

bool FsPalace_BlindPrep(int k) {
  g_fs_blind_ours = InRoom(kBlindRoom);
  if (!g_fs_blind_ours)
    return false;
  g_fs_blind[0] = g_fs_blind[1] = g_fs_blind[2] = 0;
  BYTE(dma_var6) = 0;
  BYTE(dma_var7) = 0xa0;
  sprite_delay_aux2[k] = 0x4f;
  sprite_C[k] = 8;
  sprite_D[k] = 2;
  sprite_head_dir[k] = 4;
  sprite_graphics[k] = 21;
  sprite_oam_flags[k] = 7;
  sprite_ignore_projectile[k] = 2;
  sprite_y_lo[k] += 8;
  sprite_x_lo[k] += 8;
  SetBump(k, 6);
  byte_7E0B69 = 0;
  return true;
}

static bool LinkInBox(int k, int dx, int dy, int w, int h) {
  SpriteHitBox hb;
  Link_SetupHitBox(&hb);
  uint16 x = Sprite_GetX(k) + dx, y = Sprite_GetY(k) + dy;
  hb.r4_spr_xlo = x, hb.r10_spr_xhi = x >> 8;
  hb.r5_spr_ylo = y, hb.r11_spr_yhi = y >> 8;
  hb.r6_spr_xsize = w, hb.r7_spr_ysize = h;
  return CheckIfHitBoxesOverlap(&hb);
}

// States 8 (the uncle waits for Link), 9 (shutters, music), 10 (he turns
// into Blind and goes to the back wall, as in state 1)
void FsPalace_BlindUncle(int k) {
  switch (sprite_C[k]) {
  case 8:
    sprite_oam_flags[k] = 7;
    sprite_delay_aux4[k] = 0x10;
    if (LinkInBox(k, 0, 0, 16, 24))
      Sprite_HaltAllMovement();
    if (LinkInBox(k, -8, 16, 32, 16) && (filtered_joypad_L & 0x80)) {
      Sprite_ShowMessageUnconditional(kMsgUncle);
      sprite_C[k]++;
    }
    break;
  case 9:
    sprite_C[k]++;
    BYTE(dung_flag_trapdoors_down)++;
    BYTE(dung_cur_door_pos) = 0;
    BYTE(door_animation_step_indicator) = 0;
    submodule_index = 5;
    music_control = 21;
    break;
  case 10:
    sprite_oam_flags[k] = 7;
    SpawnBossPoof(k);
    sprite_C[k] = 1;
    sprite_delay_aux2[k] = 0x60;
    sprite_graphics[k] = 9;
    sprite_y_lo[k] -= 8;
    break;
  }
}

bool FsPalace_DrawUncle(int k) {
  static const DrawMultipleData kUncle_Dmd[3] = {
    { 0, 0, 0x0e08, 2},
    {-8, 9, 0x0c20, 2},
    { 8, 9, 0x4c20, 2},
  };
  if (!FsPalace_BlindVariant() || sprite_A[k] || sprite_C[k] < 8 || sprite_C[k] > 10)
    return false;
  // the priority of the floor, not the one of Blind above everything; and
  // behind Link when he stands in front, as the people of the SNES
  sprite_obj_prio[k] = sprite_obj_prio[k] & 0xcf | 0x20;
  Sprite_DrawMultiplePlayerDeferred(k, kUncle_Dmd, 3, NULL);
  return true;
}

uint8 FsPalace_BlindOamFlags(int k, uint8 flags) {
  if (!FsPalace_BlindVariant())
    return flags;
  return sprite_C[k] >= 8 && sprite_C[k] <= 10 ? 7 : 9;
}

// The sword sends the head away from Link
bool FsPalace_BlindHeadHit(int k) {
  if (!FsPalace_BlindVariant())
    return false;
  if (Sprite_CheckDamageFromLink(k)) {
    sprite_A[k] = 3;
    SpriteSfx_QueueSfx2WithPan(k, 5);
    Sprite_ApplySpeedTowardsLink(k, 0x30);
    sprite_x_vel[k] = -(int8)sprite_x_vel[k];
    sprite_y_vel[k] = -(int8)sprite_y_vel[k];
    sprite_ai_state[k] = 0;
  }
  Sprite_CheckDamageToLink(k);
  return true;
}

// The first heads spit no fireballs and stop for a while every 128 frames
int FsPalace_BlindHeadSpit(int k) {
  if (!FsPalace_BlindVariant())
    return -2;
  if (g_fs_blind[1])
    return Blind_SpitFireball(k, 0x7f);
  if (!(sprite_subtype2[k] & 0x7f))
    sprite_delay_aux1[k] = 0x58;
  return -1;
}

bool FsPalace_BlindHeadWaits(int k) {
  if (!FsPalace_BlindVariant() || !sprite_delay_aux1[k])
    return false;
  sprite_subtype2[k] = 0;
  return true;
}

bool FsPalace_BlindHeadSlow(int k, uint8 vel, int8 limit) {
  return FsPalace_BlindVariant() && vel == (uint8)(limit / 2);
}

static int SpawnBlindHead(int k) {
  int j = Blind_SpawnHead(k);
  if (j >= 0) {
    SetBump(j, 6);
    sprite_oam_flags[j] = 5;
    sprite_defl_bits[j] |= 0x80;
    sprite_ai_state[j] = 0;
    sprite_delay_aux4[j] = 0x30;
    sprite_flags4[j] = 0x18;
    g_fs_blind[0] = 1;
  }
  return j;
}

// As many heads as the heads lost so far, one every 48 frames
bool FsPalace_BlindSpawnHeads(int k) {
  if (!FsPalace_BlindVariant())
    return false;
  sprite_graphics[k] = 10;
  int n = sprite_limit_instance;
  for (int i = 0; i < n; i++) {
    int j = SpawnBlindHead(k);
    if (j >= 0)
      sprite_delay_main[j] = (i + 1) * 48;
  }
  g_fs_blind[2] = n;
  return true;
}

void FsPalace_BlindFightStarts(void) {
  if (FsPalace_BlindVariant())
    g_fs_blind[0] = g_fs_blind[1] = g_fs_blind[2] = 0;
}

void FsPalace_BlindShielded(int k) {
  if (!FsPalace_BlindVariant())
    return;
  if (g_fs_blind[0])
    sprite_flags3[k] |= 0x40;
  else
    sprite_flags3[k] &= ~0x40;
}

bool FsPalace_BlindHeadless(void) {
  return FsPalace_BlindVariant() && g_fs_blind[0];
}

// A head sent back: it bounces off the walls, three times, then flies as a
// head again at a quarter of the speed; into Blind (slot 0) it hurts him
void FsPalace_BlindHeadBack(int k) {
  if (BlindHead_Draw(k))
    return;
  FsPalace_BlindHeadHit(k);
  Sprite_MoveXY(k);
  uint8 c = Sprite_CheckTileCollision(k);
  if (c) {
    if (!(c & 3))
      sprite_y_vel[k] = -(int8)sprite_y_vel[k];
    else
      sprite_x_vel[k] = -(int8)sprite_x_vel[k];
    if (++sprite_ai_state[k] == 3) {
      int8 vx = (int8)sprite_x_vel[k] / 4, vy = (int8)sprite_y_vel[k] / 4;
      sprite_state[k] = 0;
      int j = SpawnBlindHead(k);
      if (j >= 0) {
        sprite_y_lo[j] -= sprite_z[j];
        sprite_x_vel[j] = vx;
        sprite_y_vel[j] = vy;
        sprite_delay_main[j] = 0;
      }
    }
    return;
  }
  if (sprite_C[0] == 6 || sprite_C[0] == 7)
    return;
  SpriteHitBox hb;
  uint16 x = Sprite_GetX(k), y = Sprite_GetY(k);
  hb.r0_xlo = x, hb.r8_xhi = x >> 8;
  hb.r1_ylo = y, hb.r9_yhi = y >> 8;
  hb.r2 = hb.r3 = 15;
  Sprite_SetupHitBox(0, &hb);
  if (!CheckIfHitBoxesOverlap(&hb))
    return;
  Sprite_GiveDamage(0, 0x10, 0xa0);
  sprite_state[k] = 0;
  sprite_x_recoil[0] = sprite_x_vel[k];
  sprite_y_recoil[0] = sprite_y_vel[k];
  if (g_fs_blind[2] && --g_fs_blind[2] == 0) {
    g_fs_blind[0] = 0;
    sprite_flags4[0] = 0;
  }
  if (++g_fs_blind[1] == 6) {
    Sprite_KillFriends();
    sprite_state[0] = 4;
    sprite_A[0] = 0;
    sprite_delay_main[0] = 255;
    sprite_hit_timer[0] = 255;
    flag_block_link_menu++;
    // The sound of a dying boss (GBA 0x79). The hit just queued its own sound,
    // which is dropped first, as the SNES does when a boss dies (the end of
    // Sprite_MiniMoldorm_Recoil)
    sound_effect_2 = 0;
    SpriteSfx_QueueSfx3WithPan(0, 0x22);
  }
}

// The rooms of the bosses of the palace. The GBA adds them to the list of
// the boss rooms of the SNES (0x8A, the last one, without music)
static bool BossRoom(void) {
  static const uint8 kRooms[5] = { 0xcd, 0x69, 0xad, 0xec, 0x8a };
  return player_is_indoors && RoomData(dungeon_room_index) && InList(kRooms, sizeof(kRooms), dungeon_room_index);
}

// Entering a boss room of the palace: the boss music while the boss lives,
// silence in room 0x8A, the music as it is in room 0xEC. True if handled
bool FsPalace_BossMusic(void) {
  if (!BossRoom())
    return false;
  if (dungeon_room_index == 0x8a)
    music_control = 0xf1;
  else if (dungeon_room_index != 0xec && !Sprite_CheckIfScreenIsClear())
    music_control = 0x15;
  return true;
}

// The reward of the four bosses: a sword in the pedestal of the room above
// each arena, one of the four colors of the Four Swords. Taken as the Master
// Sword (Link north of it, facing down, A), it is received as the GBA items
// 0x4C-0x4F, with no message; one bit a boss, saved as on GBA
#define fs_palace_swords (*(uint8*)(g_ram + 0xF3B3))
static const uint8 kSwordRooms[4] = { 0xcd, 0x69, 0xad, 0xec };
// Colors 9-14 of the sword's palette, laid out as Link's sword and shield
// (9-11 and 12-15): green, red, blue, purple
static const uint16 kSwordColors[4][6] = {
  { 0x7fff, 0x1b71, 0x1e60, 0x47f8, 0, 0x01ff },
  { 0x7fff, 0x01ff, 0x1078, 0x369e, 0, 0x1b71 },
  { 0x7fff, 0x7f51, 0x65ca, 0x7fd7, 0, 0x7e56 },
  { 0x7fff, 0x7e56, 0x44b4, 0x7efa, 0, 0x7f51 },
};

static int SwordIndex(void) {
  const uint8 *p = memchr(kSwordRooms, dungeon_room_index, sizeof(kSwordRooms));
  return p && dungeon_room_index < 0x100 ? (int)(p - kSwordRooms) : -1;
}

// The GBA has a ninth sprite palette for the swords; here they take the
// right half of palette 0 (the dungeon colors, unused in these rooms)
static void SetSwordColors(int i) {
  SetObjColors(0x89, kSwordColors[i], 6);
}

// Called by the two tags of a boss room once the boss is defeated: the sword
// in the middle of the pedestal (the column Link is in, the top row of the
// room), unless taken already or there
static void SpawnSword(void) {
  int i = SwordIndex();
  if (i < 0 || fs_palace_swords >> i & 1)
    return;
  if (SpritePresent(0x62, -1))
    return;
  SpriteSpawnInfo info;
  int k = Sprite_SpawnDynamicallyEx(0, 0x62, &info, 14);
  if (k < 0)
    return;
  sprite_x_lo[k] = 0x7e;
  sprite_x_hi[k] = link_x_coord >> 8;
  sprite_y_lo[k] = 0x6e;
  sprite_y_hi[k] = (dungeon_room_index >> 4) * 2;
  sprite_subtype2[k] = 5;
  sprite_A[k] = i;
  sprite_floor[k] = link_is_on_lower_level;
  SetSwordColors(i);
}

// The GBA draws the sword as the Master Sword in its pedestal in the Lost
// Woods (its five tiles of sprite sheet 54: grip, the two halves of the
// guard, shadow, blade), recolored: the SNES color indices 1-7 become those of
// the sword palette (white, orange gem, greens, black outline). Here they are
// put in the last characters of the room's sprite sheets: once its boss is
// defeated a boss room of the palace has no other sprite
enum { kSwordChar = 0x1f8 };
static const uint8 kSwordTiles[5] = { 0x04, 0x13, 0x14, 0x20, 0x30 };

static void LoadSwordTiles(void) {
  static uint16 tiles[5][16];
  static bool ready;
  if (!ready) {
    static const uint8 kColor[8] = { 0, 9, 14, 11, 12, 13, 10, 11 };
    static uint8 sheet[0x600];
    Decomp_spr(sheet, 54);
    for (int i = 0; i < 5; i++) {
      const uint8 *src = sheet + kSwordTiles[i] * 24;
      for (int y = 0; y < 8; y++) {
        uint8 p[4] = { 0 };
        for (int x = 0; x < 8; x++) {
          int s = 7 - x;
          int v = (src[y * 2] >> s & 1) | (src[y * 2 + 1] >> s & 1) << 1 | (src[16 + y] >> s & 1) << 2;
          for (int b = 0; b < 4; b++)
            p[b] |= (kColor[v] >> b & 1) << s;
        }
        tiles[i][y] = p[0] | p[1] << 8;
        tiles[i][8 + y] = p[2] | p[3] << 8;
      }
    }
    ready = true;
  }
  memcpy(&g_zenv.vram[0x4000 + kSwordChar * 16], tiles, sizeof(tiles));
}

// As MasterSword_Draw: grip, guard, shadow and blade
static void DrawSword(int k) {
  static const int8 kX[5] = { 0, -8, 0, -8, 0 };
  static const int8 kY[5] = { -8, 0, 0, 8, 8 };
  PrepOamCoordsRet info;
  if (Sprite_PrepOamCoordOrDoubleRet(k, &info))
    return;
  LoadSwordTiles();
  OamEnt *oam = GetOamCurPtr();
  uint8 flags = (info.flags & 0x30) | 1;  // palette 0, second name table
  for (int i = 0; i < 5; i++)
    SetOamHelper0(oam + i, info.x + kX[i], info.y + kY[i], (kSwordChar + i) & 0xff, flags, 0);
}

// The barrier of room 0x78 (sprite 0x40): as on GBA the sword breaks it only
// once the four swords of the bosses have been taken, whatever sword Link
// has; until then it gives him a shock. Elsewhere the SNES rule (zaps)
bool FsPalace_BarrierZaps(bool zaps) {
  if (!RoomData(dungeon_room_index) || dungeon_room_index != 0x78)
    return zaps;
  return (fs_palace_swords & 0xf) != 0xf;
}

// Item menu: as on GBA, inside the palace the box of the pendants and
// crystals shows the four swords of its bosses (bit i: sword i taken)
bool FsPalace_MenuSwords(void) {
  return FsPalace_LinkInside();
}

int FsPalace_SwordsTaken(void) {
  return fs_palace_swords & 0xf;
}

// Sprite 0x62, subtype 5
void FsPalace_Sword(int k) {
  SetSwordColors(sprite_A[k] & 3);
  DrawSword(k);
  if (Sprite_ReturnIfInactive(k))
    return;
  if (Sprite_CheckIfLinkIsBusy() || !Sprite_CheckDamageToLink_same_layer(k) || link_direction_facing != 2 ||
      !(filtered_joypad_L & 0x80))
    return;
  item_receipt_method = 0;
  Link_ReceiveItem(0x4c + (sprite_A[k] & 3), 0);
  sprite_state[k] = 0;
  fs_palace_swords |= 1 << (sprite_A[k] & 3);
}

// The shutters of a boss room of the palace open once its boss is defeated
// (the SNES looks at the crystal of the dungeon), and the music of the palace
// comes back. -1 elsewhere
int FsPalace_BossDoorsOpen(void) {
  if (!BossRoom())
    return -1;
  if (!(dung_savegame_state_bits & 0x8000))
    return 0;
  music_control = kMusicDarkDungeon;
  SpawnSword();
  return 1;
}

// A shutter of a boss room of the palace has just closed: tags 0x15 and
// 0x25 are set again, as on GBA. With the boss defeated the shutters open
// again at once, with the jingle, also after the one-way shutter that
// closes behind Link (the SNES had cleared the tags: they stayed closed)
void FsPalace_ShutterClosed(void) {
  if (!BossRoom())
    return;
  dung_hdr_tag[0] = 0x15;
  dung_hdr_tag[1] = 0x25;
}

// Tag 0x25 in a boss room of the palace, the boss defeated (on entering
// too): no crystal falls, the jingle of a solved room plays, as on GBA (the
// reward comes later). True if handled
bool FsPalace_BossPrize(void) {
  if (!BossRoom())
    return false;
  sound_effect_2 = 0x1b;
  SpawnSword();
  return true;
}

// A boss of the palace leaves no heart container: the room only records it as
// defeated (the reward comes later). True if handled
bool FsPalace_BossDefeated(void) {
  if (!BossRoom())
    return false;
  dung_savegame_state_bits |= 0x8000;
  return true;
}

// In room 0xDD the torch burns a little longer on GBA (0xE0 instead of 0xC0):
// while it burns the water flows slowly
uint8 FsPalace_TorchTime(uint8 t) {
  return InRoom(0xdd) ? 0xe0 : t;
}

// ---------------------------------------------------------------------------
// Room 0x8A, the last of the palace: four Link copies, one after the other,
// in the colors of the four swords (green, red, blue, purple). The GBA has a
// sprite of its own for them; here sprite 0x58 (found only in the overworld)
// stands in for it. As on GBA: when Link walks to the middle of the room the
// four swords fly from him to the corners and rise away one by one, then the
// first copy comes down where the first sword was. Each copy is drawn as Link
// (LinkOam_DrawCopy: his tables, a second copy of his graphics, the colors
// of the copy) and fights with Link's moves
enum { kCopyRoom = 0x8a, kCopyType = 0x58 };
// g_fs_copy: the pose of Link's tables the copy is drawn in, the size of its
// blade, the index of the copy (0-3, 4 once all are defeated), no contact
// damage either way (1), the slot not drawn (0xFF none), the frames Link has
// worn the Magic Cape
enum { kCpPose, kCpBlade, kCpIndex, kCpNoContact, kCpHidden, kCpCharge };
// States, as the GBA numbers them
enum {
  kCpIdle = 0, kCpChase = 1, kCpSpin = 2, kCpWhirl = 3, kCpJump = 4, kCpHit = 5, kCpDash = 6, kCpDescend = 7,
  kCpDefeat = 8, kCpJumpBack = 9, kCpFireSpin = 10, kCpWait = 11, kCpVanish = 12,
  kCpFinale = 16,  // ours: the swords of the end, after the last copy (the GBA does it in its ancilla 0x44)
};
// Poses (the pose index of Link's tables)
enum { kPoseWalk = 0, kPoseDash = 2, kPoseAppear = 4, kPoseHit = 5, kPoseLand = 10, kPoseWhirl = 0xf,
       kPoseFall = 0x15, kPoseDefeat = 0x1b, kPoseSpin = 0x27 };
// The pose 2 is also Link holding his charged sword
enum { kPoseCharged = 2 };

// The colors of the copies, laid out as Link's palette. As on GBA they go in
// sprite palette 0, the one of the boss of the room: palettes 1-4 are the
// common ones (palette 2: dash dust, cloud of the cape, sparkle of the
// charged sword), which keep their colors
static const uint16 kCopyColors[4][16] = {
  { 0x0000, 0x255b, 0x237e, 0x39ce, 0x4233, 0x14a5, 0x43d1, 0x1078, 0x5987, 0x3266, 0x0320, 0x1665, 0x2746, 0x258c, 0x1571, 0x7a18 },
  { 0x0000, 0x255b, 0x237e, 0x39ce, 0x4233, 0x14a5, 0x01ff, 0x1078, 0x5987, 0x359b, 0x091e, 0x195a, 0x1d9f, 0x258c, 0x1571, 0x7a18 },
  { 0x0000, 0x255b, 0x237e, 0x39ce, 0x4233, 0x14a5, 0x76f5, 0x1078, 0x5987, 0x6d89, 0x58c7, 0x6945, 0x6e2a, 0x258c, 0x1571, 0x7a18 },
  { 0x0000, 0x255b, 0x21de, 0x39ce, 0x4233, 0x14a5, 0x427d, 0x1078, 0x5987, 0x392b, 0x450f, 0x5012, 0x3c17, 0x258c, 0x1571, 0x7a18 },
};
enum { kCopyPalette = 0 };
// Where each copy comes down: the corner of its sword
static const uint16 kCopyPos[4][2] = { { 0x1548, 0x1153 }, { 0x15a7, 0x1153 }, { 0x1548, 0x119e }, { 0x15a7, 0x119e } };
// The tip of the blade in the spin, by direction (up, down, left, right) and
// frame of the pose
static const int8 kBladeX[36] = {
  18, 14, 10, 8, 7, 6, 4, -2, -5, -2, 0, 4, 6, 7, 8, 10, 14, 18,
  -7, -10, -13, -15, -15, -15, -15, -12, -10, 20, 23, 26, 30, 30, 30, 30, 25, 22,
};
static const int8 kBladeY[36] = {
  -3, -8, -12, -12, -12, -12, -12, -12, -12, 15, 20, 24, 24, 24, 24, 24, 20, 15,
  -2, 0, 5, 6, 10, 14, 15, 19, 20, -2, 0, 5, 6, 10, 14, 15, 19, 20,
};
// The spin attack of the red copy: frame of each step by direction (the
// same as Link's kLinkSpinGraphicsByDir) and its time, as the GBA keeps them
// (the GBA doubles the time of the steps after the first)
static const uint8 kWhirlGfx[48] = {
  10, 11, 10, 6, 7, 8, 9, 2, 3, 4, 5, 10, 0, 1, 0, 2, 3, 4, 5, 6, 7, 8, 9, 0,
  12, 13, 12, 4, 5, 6, 7, 8, 9, 2, 3, 12, 14, 15, 14, 8, 9, 2, 3, 4, 5, 6, 7, 14,
};
static const uint8 kWhirlTime[12] = { 3, 5, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
// The jump of the blue copy (state 4): frame of the pose and time of each
// step; the purple copy stays a shorter time on the ground after it
static const uint8 kJumpGfx[5] = { 0x12, 0x13, 0x14, 0x15, 0x16 };
static const uint8 kJumpTime[2][5] = { { 5, 5, 0x10, 4, 0x26 }, { 5, 5, 0x10, 4, 0x12 } };
// The defeat: frame and time of each step
static const uint8 kDefeatGfx[15] = { 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 4, 5, 5 };
static const uint8 kDefeatTime[15] = { 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 3, 3, 0x30 };

static int IntAbs(int v) {
  return v < 0 ? -v : v;
}

static bool CopyRoom(void) {
  return player_is_indoors && InRoom(kCopyRoom);
}

bool FsPalace_IsLinkCopy(int k) {
  return sprite_type[k] == kCopyType && CopyRoom();
}

// The swords of the start borrow colors 9-14 of sprite palettes 0-3: once
// they are gone palettes 1-3 get theirs back (as Palette_Load_SpriteMain);
// palette 0 is the copy's from then on
static void RestoreMainSpriteColors(void) {
  const uint16 *src = kPalette_MainSpr + (overworld_screen_index & 0x40 ? 60 : 0);
  for (int p = 1; p < 4; p++) {
    memcpy(main_palette_buffer + 0x80 + p * 16 + 9, src + (p - 1) * 15 + 8, 6 * 2);
    memcpy(aux_palette_buffer + 0x80 + p * 16 + 9, src + (p - 1) * 15 + 8, 6 * 2);
  }
  flag_update_cgram_in_nmi++;
}

// Link wears the Magic Cape (the GBA looks at its own copy of link_cape_mode):
// after 48 frames of it the copy vanishes too, as long as he keeps it on
static bool LinkCaped(void) {
  return link_cape_mode != 0;
}

// Link is in the swing of his sword
static bool LinkSwinging(void) {
  return (uint8)(button_b_frames - 1) <= 7;
}

// The speed v towards Link: the GBA aims at his very position (Sprite_
// ApplySpeedTowardsLink aims 8 pixels lower)
static ProjectSpeedRet CopySpeedToLink(int k, uint8 v) {
  return Sprite_ProjectSpeedTowardsLocation(k, link_x_coord, link_y_coord, v);
}

static void CopyMoveToLink(int k, uint8 v) {
  ProjectSpeedRet pt = CopySpeedToLink(k, v);
  sprite_x_vel[k] = pt.x;
  sprite_y_vel[k] = pt.y;
}

static void CopyToIdle(int k, uint8 delay, int bump) {
  sprite_ai_state[k] = kCpIdle;
  sprite_A[k] = 0;
  sprite_graphics[k] = 0;
  sprite_delay_main[k] = delay;
  g_fs_copy[kCpPose] = kPoseWalk;
  g_fs_copy[kCpNoContact] = 0;
  SetBump(k, bump);
}

// The copy (index g_fs_copy[kCpIndex]) appears: it comes down after delay
static void CopyAppear(int k, uint8 delay) {
  int i = g_fs_copy[kCpIndex] & 3;
  sprite_D[k] = 2;
  sprite_delay_main[k] = delay;
  sprite_ai_state[k] = kCpDescend;
  sprite_A[k] = 0;
  sprite_graphics[k] = 6;
  sprite_health[k] = 0xff;
  sprite_z[k] = 0;
  sprite_z_vel[k] = 0;
  sprite_flags2[k] = (sprite_flags2[k] & 0xe0) | 12;  // Link's 12 pieces and the shadow
  g_fs_copy[kCpHidden] = k;
  g_fs_copy[kCpPose] = kPoseAppear;
  g_fs_copy[kCpNoContact] = 1;
  Sprite_SetX(k, kCopyPos[i][0]);
  Sprite_SetY(k, kCopyPos[i][1]);
  SetObjColors(0x80 + kCopyPalette * 16 + 1, kCopyColors[i] + 1, 15);
  if (i == 0)
    music_control = 0x15;
}

// The four swords of the start (as the GBA does them): from where Link
// stands each flies at speed 8 (half a pixel a frame) to a point over a dark
// square of a corner; once all are there each waits its time, then rises
// faster and faster (its height speed one sixteenth of a pixel a frame more
// each frame) into the sky. The GBA stops them 128 pixels up, off its smaller
// screen: here they go on until they are off ours. In front of everything,
// with the shadow of a thing in the air below (smaller as they rise, none past
// 64 pixels) and the sparkle of the charged sword each frame. Positions as the
// GBA keeps them: the top left corner of the 16 pixels wide sword
static const uint16 kSwordTarget[4][2] = { { 0x1546, 0x113e }, { 0x15a7, 0x113e }, { 0x1546, 0x118e }, { 0x15a7, 0x118e } };
static const uint8 kSwordWait[4] = { 0x60, 0x80, 0xa0, 0xc0 };

// The height of sword i (negative: up) d frames after all of them are in place
static int SwordHeight(int i, int d) {
  int n = d - (kSwordWait[i] - 0x40) + 1;  // frames it has been rising
  return n <= 0 ? -1 : -1 - n * (n + 1) / 32;
}

// Sword i is above the shown screen (the view can show more than the game's
// camera), risen d frames after all of them are in place
static bool SwordGone(int i, int d) {
  int x, y, w, h;
  HdWorld_ScreenRect(&x, &y, &w, &h);
  return kSwordTarget[i][1] + SwordHeight(i, d) + 24 < y;
}

static int SwordFlyTime(int k, int i) {
  int dx = kSwordTarget[i][0] - Sprite_GetX(k), dy = kSwordTarget[i][1] - Sprite_GetY(k);
  return 2 * IntMax(IntAbs(dx), IntAbs(dy));
}

// The sparkle of the charged sword (ancilla 0x3C) near the point x, y
static void SwordSparkle(int x, int y) {
  int j;
  for (j = kAncilla_Slots - 1; ancilla_type[j] != 0; )
    if (--j < 0)
      return;
  ancilla_type[j] = 0x3c;
  ancilla_step[j] = 0;
  ancilla_floor[j] = link_is_on_lower_level;
  ancilla_item_to_link[j] = 0;
  ancilla_timer[j] = 4;
  uint8 r = GetRandomNumber();
  Ancilla_SetXY(j, x + 2 + (r >> 5), y - 2 + (r & 0xf));
}

// Sword i at x, y (its top left corner, as the GBA keeps it), z pixels up
// (negative), in the 6 OAM entries from oam (GBA 0x81262F4)
static void DrawFlyingSword(OamEnt *oam, int i, int x, int y, int z, uint8 flags) {
  // the pieces of the sword (LoadSwordTiles) without the shadow of its
  // pedestal, from the middle of the 16 pixels
  static const int8 kX[4] = { 0, -8, 0, 0 };
  static const int8 kY[4] = { -8, 0, 0, 8 };
  static const uint8 kPiece[4] = { 0, 1, 2, 4 };
  SetObjColors(0x80 + i * 16 + 9, kSwordColors[i], 6);
  int sx = x - BG2HOFS_copy2 + 8, sy = y - BG2VOFS_copy2 + 8 + z;
  for (int j = 0; j < 4; j++)
    SetOamHelper0(oam + j, sx + kX[j], sy + kY[j], (kSwordChar + kPiece[j]) & 0xff, 0x30 | i << 1 | 1, 0);
  // high in the sky, far from the hidden copy that draws it: its own place
  Sprite_OamOwnPlace(oam, 4, x + 8, y + z + 12);
  if (z > -0x40) {
    AncillaDraw_Shadow(oam + 4, z > -0x20 ? 1 : 2, x - BG2HOFS_copy2 + 2, y - BG2VOFS_copy2 + 0x20, flags & 0x30);
    Sprite_OamOwnPlace(oam + 4, 2, x + 8, y + 0x20);
  }
  SwordSparkle(x, y + z);
}

static void DrawIntroSwords(int k, int t, int all) {
  PrepOamCoordsRet info;
  if (Sprite_PrepOamCoordOrDoubleRet(k, &info))
    return;
  LoadSwordTiles();
  OamEnt *oam = GetOamCurPtr();
  for (int i = 0; i < 4; i++, oam += 6) {
    for (int j = 0; j < 6; j++)
      oam[j].y = 0xf0;
    int x = kSwordTarget[i][0], y = kSwordTarget[i][1], z = -1, f = SwordFlyTime(k, i);
    if (t < f) {
      x = Sprite_GetX(k) + (x - Sprite_GetX(k)) * t / f;
      y = Sprite_GetY(k) + (y - Sprite_GetY(k)) * t / f;
    } else if (t > all) {
      if (SwordGone(i, t - all))
        continue;
      z = SwordHeight(i, t - all);
    }
    DrawFlyingSword(oam, i, x, y, z, info.flags);
  }
}

// The swords of the start are shown: their sparkles go behind them (ancilla.c)
bool FsPalace_IntroSwordsFlying(void) {
  if (!CopyRoom())
    return false;
  for (int k = 0; k < 16; k++)
    if (FsPalace_IsLinkCopy(k) && (sprite_ai_state[k] == kCpWait && sprite_A[k] ||
                                   sprite_ai_state[k] == kCpFinale && sprite_A[k] < 5))
      return true;
  return false;
}

// State 11: hidden until Link walks to the middle of the room, then the
// swords (Link stands still while they fly), then the first copy
static void CopyWait(int k) {
  if (sprite_A[k] == 0) {
    if (link_y_coord > 0x117f)
      return;
    sprite_A[k] = 1;
    Sprite_SetX(k, link_x_coord);
    Sprite_SetY(k, link_y_coord);
    sprite_C[k] = sprite_B[k] = 0;
    sprite_flags2[k] = (sprite_flags2[k] & 0xe0) | 23;  // 4 swords of 4 pieces and 2 of shadow
    flag_is_link_immobilized = 1;
    link_direction = 0;
    return;
  }
  int t = sprite_C[k] | sprite_B[k] << 8, all = 0;
  for (int i = 0; i < 4; i++)
    all = IntMax(all, SwordFlyTime(k, i));
  if (t > all && SwordGone(0, t - all) && SwordGone(1, t - all) && SwordGone(2, t - all) && SwordGone(3, t - all)) {
    flag_is_link_immobilized = 0;
    RestoreMainSpriteColors();
    CopyAppear(k, 0x20);
    return;
  }
  // the swords are in the air: no soft shadow of the HD light (hd_fx.c), only
  // the game's one
  g_sprite_hop_age[k] = sprite_type[k] + 1;
  DrawIntroSwords(k, t, all);
  // the GBA's own sounds (hd_chime.c): the hum while the swords are in the
  // air, a breath when each one starts to rise
  HdChime_SwordsFlying();
  for (int i = 0; i < 4; i++)
    if (t - all == kSwordWait[i] - 0x41)
      HdChime_SwordFall();
  t++;
  sprite_C[k] = t, sprite_B[k] = t >> 8;
}

// The palette of the hit timer (sprite_obj_prio) goes over the copy's one, as
// for every enemy: the run through the palettes, or grey with Fewer flashes GBA
static void DrawCopy(int k) {
  PrepOamCoordsRet info;
  if (Sprite_PrepOamCoordOrDoubleRet(k, &info))
    return;
  OamEnt *oam = GetOamCurPtr();
  int x = Sprite_GetX(k) - BG2HOFS_copy2, y = Sprite_GetY(k) - BG2VOFS_copy2 - 4 - (int8)sprite_z[k];
  // off the ground (the jump, the fall from the sky) it stays in front of
  // the walls, as on GBA: the top of the walls is not over the sprites there
  uint16 prio = sprite_z[k] ? 0x3000 : (info.flags & 0x30) << 8;
  LinkOam_DrawCopy(oam, &bytewise_extended_oam[oam - oam_buf], x, y, sprite_D[k] >> 1, g_fs_copy[kCpPose],
                   sprite_graphics[k], prio, kCopyPalette ^ (sprite_obj_prio[k] >> 1 & 7), true);
  SpriteDraw_Shadow(k, &info);
}

// Vanished (state 12): as on GBA its shadow is still drawn, following Link
static void DrawCopyShadowOnly(int k) {
  PrepOamCoordsRet info;
  if (Sprite_PrepOamCoordOrDoubleRet(k, &info))
    return;
  OamEnt *oam = GetOamCurPtr();
  for (int i = 0; i < 12; i++)
    oam[i].y = 0xf0;
  SpriteDraw_Shadow(k, &info);
}

// The copy runs into a wall: the screen shakes (ancilla 0x1D, as Link's
// AncillaAdd_DashTremor) with the direction and position of the copy, as
// the GBA does it
static void CopyDashTremor(int k) {
  static const uint8 kDir[4] = { 2, 2, 0, 0 }, kMid[2] = { 0x80, 0x78 };
  if (AncillaAdd_CheckForPresence(0x1d))
    return;
  int j = Ancilla_AddAncilla(0x1d, 1);
  if (j < 0)
    return;
  ancilla_item_to_link[j] = 16;
  ancilla_L[j] = 0;
  int d = ancilla_dir[j] = kDir[sprite_D[k] >> 1 & 3];
  uint8 y = Sprite_GetY(k) - BG2VOFS_copy2, x = Sprite_GetX(k) - BG2HOFS_copy2;
  Ancilla_SetY(j, (d ? y : x) < kMid[d >> 1] ? 3 : -3);
}

// The dust of the dash (ancilla 0x1E, one at a time as Link's), at the feet
// of the copy: moving 1 (small puffs), 0 the big cloud of the run, as the
// GBA calls it with the copy's position
static void CopyDashDust(int k, int moving) {
  static const int8 kX[4] = { 4, 4, 6, 0 }, kY[4] = { 20, 4, 16, 16 };
  int j = Ancilla_AddAncilla(0x1e, 0);
  if (j < 0)
    return;
  int d = sprite_D[k] >> 1 & 3;
  ancilla_step[j] = moving;
  ancilla_item_to_link[j] = 0;
  ancilla_timer[j] = 3;
  ancilla_dir[j] = d;
  if (moving)
    Ancilla_SetXY(j, Sprite_GetX(k) + kX[d], Sprite_GetY(k) + kY[d]);
  else
    Ancilla_SetXY(j, Sprite_GetX(k), Sprite_GetY(k) + 20);
}

// The cloud the copy vanishes in and comes back from (Link's cape cloud)
static void CopyCloud(int k) {
  int i = Ancilla_AddAncilla(0x23, 4);
  if (i < 0)
    return;
  ancilla_step[i] = 1;
  ancilla_item_to_link[i] = 0;
  ancilla_aux_timer[i] = 7;
  Ancilla_SetXY(i, Sprite_GetX(k), Sprite_GetY(k) + 4);
}

static void CopyVanishStart(int k, int b) {
  g_fs_copy[kCpNoContact] = 1;
  g_fs_copy[kCpHidden] = k;
  g_fs_copy[kCpCharge] = 0;
  sprite_delay_main[k] = 0x30;
  sprite_A[k] = 0;
  sprite_B[k] = b;
  sprite_ai_state[k] = kCpVanish;
  Sprite_ZeroVelocity_XY(k);
  CopyCloud(k);
  SpriteSfx_QueueSfx2WithPan(k, 0x14);
}

static void CopyJumpBackStart(int k) {
  sprite_A[k] = sprite_B[k] = 0;
  sprite_delay_main[k] = 0x10;
  ProjectSpeedRet pt = CopySpeedToLink(k, 0x14);
  sprite_x_vel[k] = -pt.x;
  sprite_y_vel[k] = -pt.y;
  g_fs_copy[kCpNoContact] = 1;
  sprite_ai_state[k] = kCpJumpBack;
  // (the GBA plays its sound 0x1D here, which cannot be heard)
}

static void CopyDashStart(int k) {
  sprite_ai_state[k] = kCpDash;
  sprite_A[k] = 0;
  sprite_graphics[k] = 0;
  g_fs_copy[kCpPose] = kPoseDash;
  SetBump(k, 7);
}

static void CopySpinStart(int k) {
  sprite_ai_state[k] = kCpSpin;
  sprite_A[k] = 0;
  sprite_delay_main[k] = 0x30;
  sprite_graphics[k] = 0;
  g_fs_copy[kCpPose] = kPoseSpin;
  int b = (GetRandomNumber() & 7) + 1;
  sprite_B[k] = b > 3 ? 1 : b;  // the turns of the spin
}

// What the green copy does while it chases Link: now and then it runs at
// him from afar, close by it spins
static void CopyGreen(int k, int d2) {
  if (d2 > 4096 && !(GetRandomNumber() & 0x7f))
    CopyDashStart(k);
  else if (d2 < 576)
    CopySpinStart(k);
}

// State 3 (GBA 0x8113418): a swing of the sword, then it holds it charged
static void CopyWhirlStart(int k) {
  sprite_A[k] = 0;
  sprite_delay_main[k] = 0x30;
  sprite_ai_state[k] = kCpWhirl;
  g_fs_copy[kCpPose] = kPoseSpin;
  sprite_graphics[k] = 0;
  SetBump(k, 6);
}

// What the red copy does: as the green one, but from afar it comes at Link
// in a spin attack instead of the dash
static void CopyRed(int k, int d2) {
  if (d2 > 4096 && !(GetRandomNumber() & 0x3f))
    CopyWhirlStart(k);
  else if (d2 < 576)
    CopySpinStart(k);
}

// State 4 (GBA 0x81137C8): the jump, facing down and out of reach
static void CopyJumpStart(int k) {
  sprite_B[k] = 0;
  sprite_delay_main[k] = kJumpTime[0][0];
  sprite_graphics[k] = kJumpGfx[0];
  sprite_D[k] = 2;
  g_fs_copy[kCpPose] = kPoseFall;
  sprite_ai_state[k] = kCpJump;
  g_fs_copy[kCpNoContact] = 1;
  SetBump(k, 9);
}

// What the blue copy does: it vanishes in the cloud from Link's spin
// attack when near, close by it sometimes jumps at him, and spins
static void CopyBlue(int k, int d2) {
  if (link_player_handler_state == kPlayerState_SpinAttacking && d2 < 2304)
    CopyVanishStart(k, 0);
  else if (d2 < 1369 && !(GetRandomNumber() & 0x1f))
    CopyJumpStart(k);
  else if (d2 < 576)
    CopySpinStart(k);
}

// What the purple copy does: away from Link's spin attack as the blue one,
// from afar now and then the spin attack of the red one, close by the jump
// of the blue one, and the spin
static void CopyPurple(int k, int d2) {
  if (link_player_handler_state == kPlayerState_SpinAttacking && d2 < 2304)
    CopyVanishStart(k, 0);
  else if (d2 > 4096 && !(GetRandomNumber() & 0x3f))
    CopyWhirlStart(k);
  else if (d2 < 1369 && !(GetRandomNumber() & 0x1f))
    CopyJumpStart(k);
  else if (d2 < 576)
    CopySpinStart(k);
}

static void CopyChase(int k) {
  if (!(frame_counter & 1) && ++sprite_graphics[k] == 9)
    sprite_graphics[k] = 0;
  CopyMoveToLink(k, 0x12);
  int dir = Sprite_DirectionToFaceLink(k, NULL) ^ 3;
  sprite_D[k] = sprite_head_dir[k] = dir * 2;
  int dx = link_x_coord - Sprite_GetX(k), dy = link_y_coord - Sprite_GetY(k), d2 = dx * dx + dy * dy;
  if (LinkCaped() && g_fs_copy[kCpCharge] > 0x2f) {
    CopyVanishStart(k, 1);
    return;
  }
  if (link_sword_type >= 1 && link_sword_type <= 4 && d2 < 1369 && LinkSwinging())
    CopyJumpBackStart(k);
  // (the GBA lets the copy's own move follow, also after the jump back)
  switch (g_fs_copy[kCpIndex]) {
  case 1: CopyRed(k, d2); break;
  case 2: CopyBlue(k, d2); break;
  case 3: CopyPurple(k, d2); break;
  default: CopyGreen(k, d2); break;
  }
}

// The blade of the spin at the tip of the sword for the copy's direction and
// frame (kBladeX, kBladeY), as the GBA does it
static void SpinBlade(int k) {
  int i = (sprite_D[k] >> 1) * 9 + sprite_graphics[k];
  dungmap_var8 = (uint8)kBladeX[i] << 8 | (uint8)kBladeY[i];
  g_fs_copy[kCpBlade] = 8;
}

static void CopySpin(int k) {
  if (!(frame_counter & 1)) {
    // GBA sound 0x68: the one of Agahnim spinning away (Sfx2 4), not
    // Link's spin
    if (++sprite_graphics[k] == 1)
      SpriteSfx_QueueSfx2WithPan(k, 4);
    if (sprite_graphics[k] == 8)
      sprite_A[k]++;
  }
  if (sprite_graphics[k] == 9)
    sprite_graphics[k] = 0;
  Sprite_ZeroVelocity_XY(k);
  // the parry of the sword guards: Link's sword on the blade parries it,
  // Link's sword on the copy hurts it, otherwise the blade hurts Link
  SpinBlade(k);
  Guard_ParrySwordAttacks(k);
  if (sprite_A[k] == sprite_B[k])
    CopyToIdle(k, 0x10, 5);
}

// State 3 (GBA 0x811347C), Link's spin attack: A0 the swing of the sword,
// A1 the sword held charged for 0x30 frames, A2 the spin, moving at speed
// 0x24 to where Link was and bouncing off the walls, three turns long. From
// its third step the spin hurts Link in a box of 40 pixels around the copy
// (from -10, -10). The purple copy (index 3) aims at Link again at each wall
// and rests a shorter time after it
static void CopyWhirl(int k) {
  int d = sprite_D[k] >> 1 & 3;
  switch (sprite_A[k]) {
  case 0:
    if (!(frame_counter & 1))
      sprite_graphics[k]++;
    Sprite_ZeroVelocity_XY(k);
    if (sprite_graphics[k] == 9) {
      sprite_A[k]++;
      sprite_graphics[k] = 0;
      g_fs_copy[kCpPose] = kPoseCharged;
      sprite_delay_main[k] = 0x30;
    }
    break;
  case 1:
    sprite_graphics[k] = 0;
    if (sprite_delay_main[k])
      break;
    CopyMoveToLink(k, 0x24);
    sprite_A[k]++;
    g_fs_copy[kCpPose] = kPoseWhirl;
    sprite_B[k] = sprite_C[k] = 0;
    sprite_delay_main[k] = kWhirlTime[0];
    sprite_graphics[k] = kWhirlGfx[d * 12];
    break;
  case 2:
    if (sprite_B[k] > 1) {
      dungmap_var8 = 0xf6f6;
      g_fs_copy[kCpBlade] = 0x28;
      Sprite_AttemptDamageToLinkWithCollisionCheck(k);
    }
    if (sprite_wallcoll[k]) {
      if (g_fs_copy[kCpIndex] == 3)
        CopyMoveToLink(k, 0x24);
      else if ((uint8)(sprite_wallcoll[k] - 1) <= 1)
        sprite_x_vel[k] = -sprite_x_vel[k];
      else
        sprite_y_vel[k] = -sprite_y_vel[k];
    }
    if (sprite_delay_main[k])
      break;
    if (sprite_B[k] == 2)
      SpriteSfx_QueueSfx3WithPan(k, 0x23);  // GBA 0x69: Link's spin
    if (++sprite_B[k] == 12) {
      sprite_C[k]++;
      sprite_B[k] = 2;
    }
    sprite_delay_main[k] = kWhirlTime[sprite_B[k]] * 2;
    sprite_graphics[k] = kWhirlGfx[d * 12 + sprite_B[k]];
    if (sprite_C[k] == 3)
      CopyToIdle(k, g_fs_copy[kCpIndex] == 3 ? 0x10 : 0x30, 5);
    break;
  }
}

// State 10 (GBA 0x811324C), only the purple copy after its jump back: the
// swing of the spin coming at Link at speed 0x20, which stops 16 frames
// before the end. At the end of the swing it spits the fireball of the blue
// Zazak (GBA 0x8112D58) where it faces; its blade hurts Link and cannot be
// parried
static void CopyFireSpinStart(int k) {
  sprite_A[k] = 0;
  sprite_ai_state[k] = kCpFireSpin;
  g_fs_copy[kCpPose] = kPoseSpin;
  sprite_graphics[k] = 0;
  sprite_delay_main[k] = 0x20;
  CopyMoveToLink(k, 0x20);
}

// The fireball of the blue Zazak: the GBA turns the copy to the Zazak's way
// of keeping the direction and takes away Link's shield while it is made, so
// that no shield can bounce it, then puts it in front of the copy
static void CopyFireball(int k) {
  static const int8 kX[4] = { 1, 8, -8, 16 }, kY[4] = { -8, 16, 8, 8 };
  int d = sprite_D[k] >> 1 & 3;
  uint8 dir = sprite_D[k], shield = link_shield_type;
  sprite_D[k] = d ^ 3;
  link_shield_type = 0;
  int j = Sprite_SpawnFirePhlegm(k);
  if (j >= 0) {
    Sprite_SetX(j, Sprite_GetX(k) + kX[d]);
    Sprite_SetY(j, Sprite_GetY(k) + kY[d]);
  }
  sprite_D[k] = dir;
  link_shield_type = shield;
}

static void CopyFireSpin(int k) {
  if (sprite_graphics[k] != 5) {
    // GBA sound 0x68, as in the spin of state 2
    if (!(frame_counter & 1) && ++sprite_graphics[k] == 1)
      SpriteSfx_QueueSfx2WithPan(k, 4);
    if (sprite_graphics[k] == 5)
      CopyFireball(k);
  }
  if (sprite_delay_main[k] <= 0xf)
    Sprite_ZeroVelocity_XY(k);
  SpinBlade(k);
  Sprite_AttemptDamageToLinkWithCollisionCheck(k);
  if (!sprite_delay_main[k])
    CopyToIdle(k, 0x10, 5);
}

// The height of the copy as the GBA keeps it (up is negative there)
static int8 CopyGbaZ(int k) {
  int z = (int16)(sprite_z[k] << 8 | sprite_z_subpos[k]);
  return (int8)(-z >> 8);
}

// State 4 (GBA 0x8113858), the crush of the Armos Knights: two steps still
// (it keeps the speed it had), up in a leap towards Link at speed 0x30, a
// rest in the air, then down 4 pixels a frame. In its last 16 pixels it
// hurts Link in a box of 15 pixels from 2, 5; on the ground it can be hit
// again and the screen shakes
static void CopyJump(int k) {
  switch (sprite_B[k]) {
  case 2:
    sprite_z_vel[k] = sprite_delay_main[k] + 0x20;
    CopyMoveToLink(k, 0x30);
    break;
  case 3:
    sprite_z_vel[k] = 0;
    Sprite_ZeroVelocity_XY(k);
    break;
  case 4: {
    int8 z = CopyGbaZ(k);
    if ((uint8)z > 0xef) {
      SpriteSfx_QueueSfx2WithPan(k, 0xc);  // GBA 0x29: the crush of the Armos Knight
      dungmap_var8 = 0x0205;
      g_fs_copy[kCpBlade] = 0xf;
      Sprite_AttemptDamageToLinkWithCollisionCheck(k);
    }
    if (z != 0) {
      sprite_z_vel[k] = -0x40;
      sprite_graphics[k] = 0x15;
    }
    if (z > 0) {
      g_fs_copy[kCpNoContact] = 0;
      sprite_z_vel[k] = 0;
      sprite_z[k] = sprite_z_subpos[k] = 0;
      sprite_graphics[k] = 0x16;
      CopyDashTremor(k);
    }
    Sprite_ZeroVelocity_XY(k);
    break;
  }
  default:
    sprite_z_vel[k] = 0;
    sprite_z[k] = 0;
    break;
  }
  if (sprite_delay_main[k])
    return;
  int b = ++sprite_B[k], purple = g_fs_copy[kCpIndex] == 3;
  if (b == 2)
    SpriteSfx_QueueSfx2WithPan(k, 0x20);  // GBA 0x6A
  if (b == 5) {
    CopyToIdle(k, purple ? 0x10 : 0x30, 5);
    return;
  }
  sprite_delay_main[k] = kJumpTime[purple][b];
  sprite_graphics[k] = kJumpGfx[b];
}

static void CopyDefeatStart(int k) {
  sprite_ai_state[k] = kCpDefeat;
  g_fs_copy[kCpPose] = kPoseDefeat;
  sprite_A[k] = 0;
  sprite_graphics[k] = kDefeatGfx[0];
  sprite_delay_main[k] = kDefeatTime[0];
  Sprite_ZeroVelocity_XY(k);
  g_fs_copy[kCpNoContact] = 1;
  // GBA 0x79: the sound of a dying boss (Sprite_ApplyCalculatedDamage),
  // which also empties the queue first
  sound_effect_2 = 0;
  SpriteSfx_QueueSfx3WithPan(k, 0x22);
  if (g_fs_copy[kCpIndex] == 4)
    flag_block_link_menu = 1;
}

static void CopyHit(int k) {
  if (sprite_hit_timer[k]) {
    g_fs_copy[kCpPose] = kPoseHit;
    sprite_graphics[k] = 0;
    return;
  }
  if (sprite_health[k] < (g_fs_copy[kCpIndex] == 3 ? 0x80 : 0xc0)) {
    g_fs_copy[kCpIndex]++;
    CopyDefeatStart(k);
  } else {
    CopyToIdle(k, 8, 5);
  }
}

static void CopyDefeat(int k) {
  if (sprite_delay_main[k])
    return;
  int a = ++sprite_A[k];
  if (a < 15) {
    sprite_graphics[k] = kDefeatGfx[a];
    sprite_delay_main[k] = kDefeatTime[a];
    return;
  }
  sprite_state[k] = 6;
  sprite_delay_main[k] = 15;
  sprite_flags2[k] = (sprite_flags2[k] & 0xe0) | 3;
  SpriteSpawnInfo info;
  int j = Sprite_SpawnDynamically(k, kCopyType, &info);
  if (j >= 0) {
    sprite_floor[j] = sprite_floor[k];
    if (g_fs_copy[kCpIndex] >= 4)
      CopyFinaleStart(j);  // the last one: the end of the fight
    else
      CopyAppear(j, 0x70);
  }
}

static void CopyDescend(int k) {
  switch (sprite_A[k]) {
  case 0:
    sprite_z_vel[k] = 0;
    sprite_z[k] = 112;
    if (!sprite_delay_main[k]) {
      sprite_A[k] = 1;
      sprite_delay_main[k] = 0x30;
      g_fs_copy[kCpHidden] = 0xff;
      g_fs_copy[kCpPose] = kPoseFall;
      sprite_graphics[k] = 0x14;
    }
    break;
  case 1:
    if (sprite_delay_main[k] == 5)
      SpriteSfx_QueueSfx2WithPan(k, 0x20);  // GBA 0x6A
    if (sign8(sprite_z[k])) {
      SpriteSfx_QueueSfx2WithPan(k, 0x21);
      sprite_z[k] = sprite_z_vel[k] = 0;
      sprite_A[k] = 2;
      sprite_delay_main[k] = 0x50;
      g_fs_copy[kCpNoContact] = 0;
    } else {
      sprite_z_vel[k]--;
    }
    break;
  case 2:
    if (sprite_delay_main[k] <= 0x47) {
      g_fs_copy[kCpPose] = kPoseLand;
      sprite_graphics[k] = 0;
    }
    if (!sprite_delay_main[k])
      CopyToIdle(k, 0x30, 5);
    break;
  }
}

static void CopyJumpBack(int k) {
  if (sprite_wallcoll[k] & 0xf) {
    Sprite_ZeroVelocity_XY(k);
    sprite_A[k] = 1;
  }
  if (sprite_B[k] == 0)
    sprite_z_vel[k] = sprite_delay_main[k] * 2;
  else if (sprite_z[k])
    sprite_z_vel[k] = -(0x10 - sprite_delay_main[k]) * 4;
  if (sign8(sprite_z[k]))
    sprite_z[k] = sprite_z_vel[k] = 0;
  if (sprite_delay_main[k])
    return;
  sprite_delay_main[k] = 0x10;
  if (++sprite_B[k] != 2)
    return;
  SpriteSfx_QueueSfx2WithPan(k, 0x21);
  g_fs_copy[kCpNoContact] = 0;
  if (!(GetRandomNumber() & 3))
    sprite_A[k] = 1;
  if (sprite_A[k] && g_fs_copy[kCpIndex] == 3) {
    CopyFireSpinStart(k);
  } else if (sprite_A[k]) {
    CopyDashStart(k);
  } else {
    CopyToIdle(k, 5, 5);
  }
}

// The dash: run straight where the copy faces until a wall, then bounce back
// off it
static void CopyDash(int k) {
  static const int8 kRunX[4] = { 0, 0, -48, 48 }, kRunY[4] = { -48, 48, 0, 0 };
  int d = sprite_D[k] >> 1 & 3;
  if (!(frame_counter & 1) && ++sprite_graphics[k] == 5)
    sprite_graphics[k] = 0;
  if (sprite_graphics[k] == 1 && !(frame_counter & 1) && g_fs_copy[kCpPose] != kPoseHit)
    SpriteSfx_QueueSfx2WithPan(k, 0x23);
  switch (sprite_A[k]) {
  case 0:
    // The GBA aims at a point 80 pixels from Link, but the dust (0x80AF4CC)
    // uses as scratch the cells the distance to it was just put in
    // (0x97C/0x97D), so its test of arrival always passes: the copy never
    // moves to that point and runs straight where it faces
    CopyDashDust(k, 1);
    sprite_A[k] = 1;
    sprite_x_vel[k] = kRunX[d];
    sprite_y_vel[k] = kRunY[d];
    break;
  case 1:
    CopyDashDust(k, 0);
    if (sprite_wallcoll[k] & 0xf) {
      SpriteSfx_QueueSfx3WithPan(k, 3);  // GBA 0x76: Link's dash into a wall
      CopyDashTremor(k);
      sprite_A[k] = 2;
      sprite_delay_main[k] = 0x10;
      sprite_x_vel[k] = -kRunX[d] / 2;
      sprite_y_vel[k] = -kRunY[d] / 2;
    }
    break;
  case 2:
    g_fs_copy[kCpPose] = kPoseHit;
    sprite_graphics[k] = 0;
    sprite_z_vel[k] = (sprite_delay_main[k] - 8) * 2;
    if (sign8(sprite_z[k]))
      sprite_z[k] = sprite_z_vel[k] = 0;
    if (!sprite_delay_main[k]) {
      CopyToIdle(k, 0x30, 5);
      Sprite_ZeroVelocity_XY(k);
      sprite_z[k] = sprite_z_vel[k] = 0;
    }
    break;
  }
}

// Vanished in the cloud while Link wears the cape (or, the blue copy, while
// he spins): it follows him unseen and comes back after that
static void CopyVanish(int k) {
  switch (sprite_A[k]) {
  case 0:
    if (!sprite_delay_main[k])
      sprite_A[k] = 1;
    break;
  case 1:
    CopyMoveToLink(k, 0x12);
    // it keeps turning to Link, unseen
    sprite_D[k] = sprite_head_dir[k] = (Sprite_DirectionToFaceLink(k, NULL) ^ 3) * 2;
    // B 0 (the blue copy, away from the spin attack): back as soon as Link
    // ends it; B 1: a while after he takes off the cape
    if (sprite_B[k] == 0 ? link_player_handler_state != kPlayerState_SpinAttacking :
        sprite_B[k] == 1 && !LinkCaped() && ++g_fs_copy[kCpCharge] > 0x30) {
      sprite_A[k] = 2;
      sprite_delay_main[k] = 0x20;
      CopyCloud(k);
      SpriteSfx_QueueSfx2WithPan(k, 0x15);
    }
    break;
  case 2:
    Sprite_ZeroVelocity_XY(k);
    if (!sprite_delay_main[k]) {
      CopyToIdle(k, 0xa, 5);
      g_fs_copy[kCpCharge] = 0;
      g_fs_copy[kCpHidden] = 0xff;
    }
    break;
  }
}

// The end of the fight, as the GBA does it in the steps 2-4 of its ancilla
// 0x44 (0x8125D44, 0x8125E5C) and in 0x8126210. A hidden copy (state 16,
// ours) keeps: A the step, B the angle of the swords, C their distance from
// the middle, G the time Link stands still, delay_main the time of a step,
// E and subtype2 the frames of the last step
//  2: the four swords turn around the middle of the room (0x1575, 0x1170),
//     one step of 64 and one pixel nearer every other frame, down to 0x28;
//     Link stands still for 0x50 of those. Then, once he stands on the
//     middle and the turn is back to its start, he stands still again;
//  3: 0x20 frames still;
//  4: 0x60 frames towards Link at speed 6;
//  5: the swords are gone into Link, who holds his sword up: the background
//     flashes white for 14 frames (every other frame in the SNES style),
//     back after 15 more; at 0x32 a music (here the Triforce's);
//     after 0x225 the GBA goes on to its scene of the end (hd_fsending.c)
enum { kFinaleMidX = 0x1575, kFinaleMidY = 0x1170 };

static void CopyFinaleStart(int k) {
  sprite_ai_state[k] = kCpFinale;
  sprite_A[k] = 2;
  sprite_B[k] = 0;
  sprite_C[k] = 0x80;
  sprite_G[k] = 0x50;
  sprite_E[k] = sprite_subtype2[k] = 0;
  sprite_delay_main[k] = 0xa0;
  sprite_flags2[k] = (sprite_flags2[k] & 0xe0) | 23;  // 4 swords of 4 pieces and 2 of shadow
  Sprite_SetX(k, kFinaleMidX);
  Sprite_SetY(k, kFinaleMidY);
  g_fs_copy[kCpHidden] = k;
  g_fs_copy[kCpNoContact] = 1;
  flag_is_link_immobilized = 1;
  flag_block_link_menu = 1;
  music_control = 0xf1;
}

// Where sword i is in the turn at angle a, distance r
static void FinaleTurnPos(int i, int a, int r, int *x, int *y) {
  AncillaRadialProjection p = Ancilla_GetRadialProjection((i * 16 + a) & 0x3f, r);
  *y = kFinaleMidY + (p.r2 ? -p.r0 : p.r0);
  *x = kFinaleMidX + (p.r6 ? -p.r4 : p.r4);
}

// Where sword i is after n frames of step 4: from where the turn left it
// (step 0 of the turn, distance 0x28) towards Link at speed 6, aimed anew
// every frame as the GBA does
static void FinaleFlyPos(int k, int i, int n, int *x, int *y) {
  int fx, fy;
  FinaleTurnPos(i, 0, 0x28, &fx, &fy);
  fx <<= 4, fy <<= 4;
  uint16 ox = Sprite_GetX(k), oy = Sprite_GetY(k);
  for (int j = 0; j < n; j++) {
    Sprite_SetX(k, fx >> 4);
    Sprite_SetY(k, fy >> 4);
    ProjectSpeedRet pt = Sprite_ProjectSpeedTowardsLocation(k, link_x_coord, link_y_coord, 6);
    fx += (int8)pt.x;
    fy += (int8)pt.y;
  }
  Sprite_SetX(k, ox);
  Sprite_SetY(k, oy);
  *x = fx >> 4, *y = fy >> 4;
}

// One frame of the GBA fade at the end of the fight (0x806AAD8): every
// channel of every color 4 down. True once all of them are black
static bool FinaleFadeStep(void) {
  bool black = true;
  for (int i = 0; i < 256; i++) {
    uint16 c = main_palette_buffer[i];
    int r = c & 0x1f, g = c >> 5 & 0x1f, b = c >> 10 & 0x1f;
    r = r > 4 ? r - 4 : 0, g = g > 4 ? g - 4 : 0, b = b > 4 ? b - 4 : 0;
    main_palette_buffer[i] = r | g << 5 | b << 10;
    black &= (r | g | b) == 0;
  }
  flag_update_cgram_in_nmi++;
  // black: the screen off too, or the HD lights of the torches would stay
  if (black)
    INIDISP_copy = 0;
  return black;
}

static void CopyFinale(int k) {
  int step = sprite_A[k];
  if (step == 5) {
    int t = (sprite_E[k] | sprite_subtype2[k] << 8) + 1;
    sprite_E[k] = t, sprite_subtype2[k] = t >> 8;
    link_force_hold_sword_up = 1;
    if (t == 1)
      HdChime_FinaleFlash();  // GBA sound 0x0F
    // The GBA keeps the background white for 14 frames, as it does with every
    // flash it took from the SNES (HandleScreenFlash): with the SNES style
    // the same 14 frames go white and back every other frame
    if (t <= 0xe && ((enhanced_features0 & kFeatures0_DimFlashesGba) || (t & 1))) {
      Filter_Majorly_Whiten_Bg();
      flag_update_cgram_in_nmi++;
    } else if (t <= 0x1d) {
      Palette_Restore_BG_From_Flash();
      flag_update_cgram_in_nmi++;
    }
    if (t == 0x32) {
      // GBA music 0x1F, a run of chords of its own: here the SNES music of
      // Link taking the Triforce (song 0x21), in the songs of the end, which
      // the scenes of the ending that follow keep (hd_fsending.c)
      LoadCreditsSongs();
      music_control = 0x21;
    }
    if (t > 0x225) {
      // the GBA fades every color to black first, not with the circle
      if (!FinaleFadeStep())
        return;
      // the GBA's scene of the end: the places of the Dark World and their
      // bosses, then the credits
      sprite_state[k] = 0;
      FsEnding_Start();
    }
    return;
  }
  if (!(frame_counter & 1)) {
    sprite_B[k] = (sprite_B[k] + 1) & 0x3f;
    if (--sprite_C[k] < 0x28)
      sprite_C[k] = 0x28;
    if (sprite_G[k])
      sprite_G[k]--;
  }
  int x[4], y[4];
  for (int i = 0; i < 4; i++) {
    if (step == 4)
      FinaleFlyPos(k, i, 0x60 - sprite_delay_main[k], &x[i], &y[i]);
    else  // step 3: they stay where the turn left them
      FinaleTurnPos(i, step == 2 ? sprite_B[k] : 0, step == 2 ? sprite_C[k] : 0x28, &x[i], &y[i]);
  }
  switch (step) {
  case 2:
    HdChime_FinaleHum();  // GBA loop 1, while the swords turn
    if (sprite_G[k])
      break;
    flag_is_link_immobilized = 0;
    if ((uint16)(link_y_coord - 0x1171) <= 0xe && link_x_coord > 0x1570 && link_x_coord <= 0x157f) {
      flag_is_link_immobilized = 1;
      if (sprite_B[k] == 0) {
        sprite_A[k] = 3;
        sprite_delay_main[k] = 0x20;
      }
    }
    break;
  case 3:
    if (!sprite_delay_main[k]) {
      sprite_A[k] = 4;
      sprite_delay_main[k] = 0x60;
      HdChime_FinaleSwords();  // GBA sound 0x4F
    }
    break;
  case 4:
    if (!sprite_delay_main[k]) {
      sprite_A[k] = 5;
      sprite_E[k] = sprite_subtype2[k] = 0;
      RestoreMainSpriteColors();  // the swords are gone into Link
    }
    break;
  }
  if (sprite_A[k] == 5)
    return;
  PrepOamCoordsRet info;
  if (Sprite_PrepOamCoordOrDoubleRet(k, &info))
    return;
  g_sprite_hop_age[k] = sprite_type[k] + 1;  // in the air: only the game's shadow
  LoadSwordTiles();
  OamEnt *oam = GetOamCurPtr();
  for (int i = 0; i < 4; i++, oam += 6)
    DrawFlyingSword(oam, i, x[i], y[i], 0, info.flags);
}

// Sprite 0x58 in room 0x8A. True if handled
bool FsPalace_LinkCopy(int k) {
  if (!FsPalace_IsLinkCopy(k))
    return false;
  if (sprite_ai_state[k] == kCpWait) {
    CopyWait(k);
    return true;
  }
  if (sprite_ai_state[k] == kCpFinale) {
    CopyFinale(k);
    return true;
  }
  // the index already counts a copy being beaten: it keeps its own colors
  int ci = g_fs_copy[kCpIndex] - (sprite_ai_state[k] == kCpDefeat);
  SetObjColors(0x80 + kCopyPalette * 16 + 1, kCopyColors[ci & 3] + 1, 15);
  if (g_fs_copy[kCpHidden] != k)
    DrawCopy(k);
  else if (sprite_ai_state[k] == kCpVanish)
    DrawCopyShadowOnly(k);
  if (Sprite_ReturnIfInactive(k))
    return true;
  // the frames Link has worn the cape, counted out of the cloud only
  // and from zero again each time he lets go
  if (sprite_ai_state[k] != kCpVanish) {
    if (sprite_hit_timer[k]) {
      sprite_ai_state[k] = kCpHit;
      Sprite_ZeroVelocity_XY(k);
      sprite_z[k] = sprite_z_vel[k] = 0;
      g_fs_copy[kCpCharge] = 0;
    }
    if (!LinkCaped())
      g_fs_copy[kCpCharge] = 0;
    else if (g_fs_copy[kCpCharge] < 0x30)
      g_fs_copy[kCpCharge]++;
  }
  switch (sprite_ai_state[k]) {
  case kCpIdle:
    if (!(frame_counter & 3) && ++sprite_graphics[k] == 9)
      sprite_graphics[k] = 0;
    Sprite_ZeroVelocity_XY(k);
    if (!sprite_delay_main[k]) {
      sprite_delay_main[k] = 0x30;
      sprite_A[k] = 0;
      sprite_ai_state[k] = kCpChase;
      sprite_graphics[k] = 0;
    }
    break;
  case kCpChase: CopyChase(k); break;
  case kCpSpin: CopySpin(k); break;
  case kCpWhirl: CopyWhirl(k); break;
  case kCpJump: CopyJump(k); break;
  case kCpHit: CopyHit(k); break;
  case kCpDash: CopyDash(k); break;
  case kCpDescend: CopyDescend(k); break;
  case kCpDefeat: CopyDefeat(k); break;
  case kCpJumpBack: CopyJumpBack(k); break;
  case kCpFireSpin: CopyFireSpin(k); break;
  case kCpVanish: CopyVanish(k); break;
  }
  if (sprite_state[k] != 9 || Sprite_ReturnIfRecoiling(k))
    return true;
  // no contact either way: arrows and other things of Link go through too
  sprite_ignore_projectile[k] = g_fs_copy[kCpNoContact];
  if (!g_fs_copy[kCpNoContact])
    Sprite_CheckDamageToAndFromLink(k);
  Sprite_MoveXY(k);
  Sprite_MoveZ(k);
  Sprite_CheckTileCollision(k);
  return true;
}

// The properties of a copy (as on GBA). The one of the room data sets up the
// fight; one made by the last copy is set up by it
static void CopyProperties(int k) {
  sprite_flags2[k] = 12;
  sprite_health[k] = 0xff;
  sprite_flags3[k] = 8;
  sprite_flags4[k] = 0x12;
  sprite_flags5[k] = 0x80;
  sprite_defl_bits[k] = 0;
  sprite_bump_damage[k] = 0;
  sprite_flags[k] = 0;
  sprite_oam_flags[k] = 8;
  sprite_ignore_projectile[k] = 0;
  if (SpritePresent(kCopyType, k))
    return;
  sprite_D[k] = 2;
  sprite_delay_main[k] = 0x30;
  sprite_ai_state[k] = kCpWait;
  sprite_A[k] = 0;
  g_fs_copy[kCpPose] = kPoseWalk;
  g_fs_copy[kCpBlade] = 0x10;
  g_fs_copy[kCpIndex] = 0;
  g_fs_copy[kCpNoContact] = 1;
  g_fs_copy[kCpHidden] = k;
  g_fs_copy[kCpCharge] = 0;
}

// Damage the sword makes on a copy, as on GBA: only the strongest blows
// (damage types 3-5: the spin attack of the Master Sword, the swing and the
// spin of the better swords), class 3. Other sprites keep their class cls
uint8 FsPalace_LinkCopyDamageClass(int k, uint8 cls) {
  if (!FsPalace_IsLinkCopy(k))
    return cls;
  return damage_type_determiner >= 3 && damage_type_determiner <= 5 ? 3 : 0;
}

// The size of the box of the spin's blade (Sprite_DoHitBoxesFast), as the
// GBA keeps it for the copies; other sprites keep theirs
uint8 FsPalace_LinkCopyBladeSize(int k, uint8 size) {
  return FsPalace_IsLinkCopy(k) ? g_fs_copy[kCpBlade] : size;
}

// A copy facing Link as he hits it with the sword parries the blow
bool FsPalace_LinkCopyBlocks(int k) {
  static const uint8 kFacing[4] = { 4, 6, 0, 2 };
  return FsPalace_IsLinkCopy(k) && link_direction_facing == kFacing[(sprite_D[k] >> 1 & 3) ^ 3];
}

// Rewind only (zelda_rtl.c Rewind_FrameIO): Link leaving the palace, the enemies of the tag
void FsPalace_RewindIO(SaveLoadFunc *func, void *ctx) {
#define F(v) func(ctx, &v, sizeof(v));
  F(s_leaving_palace) F(s_west_half_enemies_seen)
#undef F
}
