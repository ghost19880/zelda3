// HUD moderno: cuori e magia a sinistra, tasti Y/A/B a destra come sul
// controller, rupie e chiavi in basso a sinistra, scritta dell'azione del
// tasto A (Parla, Leggi, Apri...). Ridisegna i pezzi dell'HUD originale.
#ifndef ZELDA3_HD_HUD_H_
#define ZELDA3_HD_HUD_H_

#include "types.h"

typedef struct Ppu Ppu;

// Prima del disegno della PPU: nasconde l'HUD originale quando serve
void HdHud_BeforeRender(Ppu *ppu);
// Disegna l'HUD moderno nel frame (alla risoluzione SNES moltiplicata per scale)
void HdHud_Draw(uint8 *pixels, int pitch, int width, int height, int scale);
// Chiamata dai personaggi che parlano quando Link e' nella posizione giusta
void HdHud_CanTalk(void);
// Colours of the SNES buttons everywhere they are shown (modern HUD, the
// buttons in the modern text, the item menu badges): those of the Super
// Famicom / European controller (Y green, X blue, A red, B yellow), or of the
// North American one with English (US), French (CA) and Redux (Y and X light
// lavender, A and B purple), see UsController (hd_hud.c). ch: 'A', 'B', 'X' or 'Y'
uint32 HdHud_ButtonColor(char ch);
// Counts (arrows, bombs, heart pieces "n/4") with the game's small refill
// digits: a lone digit large, the digits of longer numbers small. Fills mask
// (kHdCountMaskH rows of max_w bytes: 0 empty, 1 outline, 2 digit; the
// digits from column 1 and row 1) and returns the width used
enum { kHdCountMaskH = 7 };
int HdHud_CountMask(const char *s, uint8 *mask, int max_w);

// Dark translucent band of the modern dialogues (HdText_Draw): mixed over
// the game with PxBlend, also known to hd_triforce.c
enum { kHdTextBandColor = 0x101a14, kHdTextBandAlpha = 170 };

// Testo moderno dei dialoghi (opzione ModernText). Dal gioco: messaggio
// nuovo o finito (la comparsa delle lettere riparte da capo)
void HdText_NewMessage(void);
// Prima che una scelta ricarichi il messaggio: le righe scritte restano sotto
void HdText_KeepLines(void);
// Comparsa delle lettere: un passo per fotogramma del gioco; Revealing =
// lettere ancora in arrivo (il gioco aspetta), RevealAll = mostrale tutte
void HdText_Tick(void);
bool HdText_Revealing(void);
void HdText_RevealAll(void);
// Prima e dopo il disegno della PPU: il riquadro originale non si disegna
void HdText_BeforeRender(Ppu *ppu);
void HdText_AfterRender(Ppu *ppu);
// true mentre un dialogo e' mostrato con il testo moderno
bool HdText_ModernActive(void);
// Single rule for "a dialogue box of the game is on the screen": the
// dialogues (14/2), those of the scenes (Agahnim beaten, Triforce) and the
// intro story, by the presence of their text. Modern and sharp text use it
bool HdText_DialogueShown(void);
// Simbolo c del font del testo moderno (9 righe di bit, il bit alto della
// larghezza a sinistra): larghezza, 0 se il simbolo e' quello del gioco
int HdText_ModernGlyph(int c, const uint16 **bits);
// The two rows above row 0 of symbol c (the mark of an accented capital,
// as wide as the symbol), NULL if it has none
const uint16 *HdText_ModernGlyphTop(int c);
// Symbol of the modern font (US / Italian codes, from 105 the Spanish
// letters) for code c of the dialogue font of the loaded language, -1 if none
int HdText_ModernCode(int c);
// The other way: code in the dialogue font of the loaded language of symbol m
// of the modern font, -1 if that font does not have it
int HdText_GameCode(int m);
// Disegna il dialogo nel frame (come HdHud_Draw)
void HdText_Draw(uint8 *pixels, int pitch, int width, int height, int scale);

#include "snes/saveload.h"
// Rewind only (zelda_rtl.c): per game frame and per draw
void HdHud_RewindIO(SaveLoadFunc *func, void *ctx);
void HdHud_RewindDrawIO(SaveLoadFunc *func, void *ctx);

#endif  // ZELDA3_HD_HUD_H_
