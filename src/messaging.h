#pragma once
#include "types.h"

const uint8 *GetDungmapFloorLayout();
uint8 GetOtherDungmapInfo(int count);
void DungMap_4();
void Module_Messaging_6();
void OverworldMap_SetupHdma();
const uint8 *GetLightOverworldTilemap();
void SaveGameFile();
void TransferMode7Characters();
void Module0E_Interface();
void Module_Messaging_0();
void Module0E_05_DesertPrayer();
void Module0E_04_RedPotion();
void Module0E_08_GreenPotion();
void Module0E_09_BluePotion();
void Module0E_0B_SaveMenu();
void Module1B_SpawnSelect();
void CleanUpAndPrepDesertPrayerHDMA();
void DesertPrayer_InitializeIrisHDMA();
void DesertPrayer_BuildIrisHDMATable();
Pair16U DesertHDMA_CalculateIrisShapeLine();
void Animate_GAMEOVER_Letters();
void GameOverText_SweepLeft();
void GameOverText_UnfurlRight();
void Module12_GameOver();
void GameOver_AdvanceImmediately();
void Death_Func1();
void GameOver_DelayBeforeIris();
void GameOver_IrisWipe();
void GameOver_SplatAndFade();
void Death_Func6();
void Death_Func4();
void Animate_GAMEOVER_Letters_bounce();
void GameOver_Finalize_GAMEOVR();
void GameOver_SaveAndOrContinue();
void Death_Func15(bool count_as_death);
void GameOver_AnimateChoiceFairy();
void GameOver_InitializeRevivalFairy();
void RevivalFairy_Main_bounce();
void GameOver_RiseALittle();
void GameOver_Restore0D();
void GameOver_Restore0E();
void GameOver_ResituateLink();
void Module0E_0A_FluteMenu();
void FluteMenu_HandleSelection();
void FluteMenu_LoadSelectedScreen();
void Overworld_LoadOverlayAndMap();
void FluteMenu_FadeInAndQuack();
void BirdTravel_Finish_Doit();
void Messaging_OverworldMap();
void WorldMap_FadeOut();
void WorldMap_LoadLightWorldMap();
void WorldMap_LoadDarkWorldMap();
void WorldMap_LoadSpriteGFX();
void WorldMap_Brighten();
void WorldMap_PlayerControl();
void WorldMap_RestoreGraphics();
void Attract_SetUpConclusionHDMA();
void WorldMap_ExitMap();
void WorldMap_SetUpHDMA();
void WorldMap_FillTilemapWithEF();
void MapFog_NewFile(int slot);
void MapFog_CopyFile(int from, int to);
const uint8 *MapFog_Frame();
const uint8 *MapFog_CloudTiles();
void WorldMap_HandleSprites();
bool OverworldMap_CheckForPendant(int k);
bool OverworldMap_CheckForCrystal(int k);
void Module0E_03_DungeonMap();
void Module0E_03_01_DrawMap();
void Module0E_03_01_00_PrepMapGraphics();
void Module0E_03_01_01_DrawLEVEL();
void Module0E_03_01_02_DrawFloorsBackdrop();
void DungeonMap_BuildFloorListBoxes(uint8 t5, uint16 r14);
void Module0E_03_01_03_DrawRooms();
void DungeonMap_DrawBorderForRooms(uint16 pd, uint16 mask);
void DungeonMap_DrawFloorNumbersByRoom(uint16 pd, uint16 r8);
void DungeonMap_DrawDungeonLayout(int pd);
void DungeonMap_DrawSingleRowOfRooms(int i, int arg_x);
int DungeonMap_Index(void);
bool DungeonMap_Available(void);
void DungeonMap_SyncFloor(void);
void DungeonMap_PatchChr(int dung, uint16 *chr);
void DungeonMap_FloorRange(int *lo, int *hi);
void DungeonMap_FloorTiles(int floor, uint16 *out);
bool DungeonMap_LinkSpot(int *x, int *y);
bool DungeonMap_BossSpot(int *floor, int *x, int *y);
void DungeonMap_DrawRoomMarkers();
void DungeonMap_HandleInputAndSprites();
void DungeonMap_HandleInput();
void DungeonMap_HandleMovementInput();
void DungeonMap_HandleFloorSelect();
void DungeonMap_ScrollFloors();
void DungeonMap_DrawSprites();
void DungeonMap_DrawLinkPointing(int spr_pos, uint8 r2, uint8 r3);
int DungeonMap_DrawBlinkingIndicator(int spr_pos);
int DungeonMap_DrawLocationMarker(int spr_pos, uint16 r14);
int DungeonMap_DrawFloorNumberObjects(int spr_pos);
void DungeonMap_DrawFloorBlinker();
int DungeonMap_DrawBossIcon(int spr_pos);
int DungeonMap_DrawBossIconByFloor(int spr_pos);
void DungeonMap_RecoverGFX();
void ToggleStarTilesAndAdvance();
void Death_InitializeGameOverLetters();
void CopySaveToWRAM();
void RenderText();
void RenderText_PostDeathSaveOptions();
void Text_Initialize();
void Text_Initialize_initModuleStateLoop();
void Text_InitVwfState();
void Text_LoadCharacterBuffer();
// messaggi aggiunti dopo i 397 del gioco: possono mancare nei dialoghi di una
// lingua, quindi prima di usarli si controlla con Dialogue_HasMessage
enum { kMsg_GoldPotion = 397, kMsg_GoldPotionShop = 398 };
// Items as in FSA (FsaItems): the item receipt texts with how the held button
// works, used in place of the original ones (Dialogue_FsaItemMessage)
enum { kMsg_FsaBoomerang = 399, kMsg_FsaMagicBoomerang, kMsg_FsaBow,
       kMsg_FsaIceRod, kMsg_FsaFireRod, kMsg_FsaHammer };
// GBA shop in the Village of Outcasts (hd_gbashop.c)
enum { kMsg_GbaShopGoldBeeShow = 405, kMsg_GbaShopGoldBeeSale, kMsg_GbaShopGoldBee,
       kMsg_GbaShopFairy };
int Dialogue_FsaItemMessage(int msg);
bool Dialogue_HasMessage(int i);
// Modern text: lines used by the loaded message and the first one with text
void Text_MeasureMessage(int *lines, int *first);
// Testo moderno: la riga piu' lunga di tutti i messaggi del gioco
int Text_MaxLineWidth(int (*adv)(int c));
// Testo moderno: il messaggio aspetta un tasto
bool Text_WaitingForKey(void);
// Testo moderno: ripete le lettere gia' scritte del messaggio
void Text_ReplayMessage(void (*on_char)(int line, int slot, int c), void (*on_lines_up)(void));
// Modern text: all the letters of the loaded message, a space for each new line
int Text_MessageLetters(uint8 *out, uint8 *real, int max);
uint8 *Text_WritePlayerName(uint8 *p);
// Testo moderno: strisce da 4 pixel (0-42) gia' cancellate della riga nelle
// pagine delle fanciulle (Correzioni minori GBA)
int Text_PageClearCols(int line);
uint8 Text_FilterPlayerNameCharacters(uint8 a);
void Text_Render();
void RenderText_Draw_Border();
void RenderText_Draw_BorderIncremental();
void RenderText_Draw_CharacterTilemap();
void RenderText_Draw_MessageCharacters();
void RenderText_Draw_Finish();
void VWF_RenderSingle(int c);
void RenderText_Draw_Choose2LowOr3();
void RenderText_Draw_ChooseItem();
void RenderText_FindYItem_Previous();
void RenderText_FindYItem_Next();
void RenderText_DrawSelectedYItem();
void RenderText_Draw_Choose2HiOr3();
void RenderText_Draw_Choose3();
void RenderText_Draw_Choose1Or2();
bool RenderText_Draw_Scroll();
void RenderText_SetDefaultWindowPosition();
void RenderText_DrawBorderInitialize();
uint16 *RenderText_DrawBorderRow(uint16 *d, int y);
void Text_BuildCharacterTilemap();
void RenderText_Refresh();
void Text_GenerateMessagePointers();
void DungMap_LightenUpMap();
void DungMap_Backup();
void DungMap_FadeMapToBlack();
void DungMap_RestoreOld();
void Death_PlayerSwoon();
void Death_PrepFaint();
void DisplaySelectMenu();
bool DidPressButtonForMap();
