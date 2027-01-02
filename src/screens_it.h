#ifndef ZELDA3_SCREENS_IT_H_
#define ZELDA3_SCREENS_IT_H_

#include "types.h"

// Scritte italiane disegnate con le lettere del gioco fuori dal menu Start:
// selezione dei giochi, didascalie del finale, storia dell'avventura nei
// titoli di coda e "Fine". Attive con la lingua "it" (HudIt_Active).

// Selezione, copia e cancellazione dei giochi e scelta del nome: dopo che
// l'NMI ha scritto le strisce nella mappa dello sfondo, cambia le parole
// inglesi con quelle italiane nelle stesse righe
void ScreensIt_FileSelectAfterStripes(void);
// A quick save was loaded: the scroll of the name entry of older ones
void ScreensIt_LoadedState(void);

// Didascalie della scena del finale: dati nel formato di kEnding0_Data
// (orig..orig_end sono quelli originali della scena, servono le righe).
// Falso se resta il testo originale
bool ScreensIt_EndingScene(int scene, const uint8 *orig, const uint8 *orig_end,
                           const uint8 **cur, const uint8 **end);
// The captions of the palace scenes of the ending (hd_fsending.c), in the
// same format: the number of the dungeon and its name, or the boss
void ScreensIt_FsEndingCaption(int scene, const uint8 **cur, const uint8 **end);

// Map entry of an ending or credits character: kEnding_MapData, or the mark
// of a Spanish letter (codes from 160) put in the row above the letter
uint16 ScreensIt_EndingMapEntry(uint8 c);

// Riga row dei titoli di coda nel formato di kEnding_Credits_Text
// (colonna, lunghezza, caratteri), o NULL per quella originale
const uint8 *ScreensIt_CreditsRow(int row);

// Colonna delle cifre delle vite nella storia dell'avventura
int ScreensIt_CreditsDigitsColumn(void);

// The quest log, the credits after the Palace of the Four Swords: its tiles and
// palettes (over the font and the palettes of the credits, the screen black)
void ScreensIt_QuestLogLoad(void);
// The 32 map entries of row `row` of it (0-255)
void ScreensIt_QuestLogRow(int row, uint16 *dst);
// Whether row `row`, the last one written, is the top half of the play time
bool ScreensIt_QuestLogTimeHalfDrawn(int row);

typedef struct Ppu Ppu;
// Around the drawing of screen line `line`: the ending captions with an odd
// number of letters go right on BG3, put in the middle to the pixel
void ScreensIt_Bg3LineBegin(Ppu *ppu, int line);
void ScreensIt_Bg3LineEnd(Ppu *ppu);
// The file select, copy, erase or name screen is in the picture, also in the
// frame after a game is chosen: its background goes on in the wide-screen bands
bool ScreensIt_FileSelectShown(const Ppu *ppu);
// "Nintendo presenta" all'inizio e "Fine" al posto di "The End" alla fine
// dei titoli di coda, solo mentre la
// PPU disegna il fotogramma (rimessi da ScreensIt_AfterRender)
void ScreensIt_BeforeRender(Ppu *ppu);
void ScreensIt_AfterRender(Ppu *ppu);

#endif  // ZELDA3_SCREENS_IT_H_
