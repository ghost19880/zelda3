// Lavori in parallelo per gli effetti HD: un compito si divide in parti
// (strisce dell'immagine) che girano insieme su piu' core
#ifndef ZELDA3_HD_PAR_H_
#define ZELDA3_HD_PAR_H_

enum { kHdParMaxParts = 11 };

// fn(ctx, parte, inizio, fine) per i pezzi di [0, n); ritorna quando sono
// tutti finiti. "parte" e' il thread (0 .. kHdParMaxParts-1): una parte puo'
// fare piu' pezzi, uno dopo l'altro. Solo dal thread del gioco. Con un solo
// core gira tutto qui
typedef void HdParFunc(void *ctx, int part, int begin, int end);
// pezzi piccoli presi uno alla volta: va bene quando il lavoro non e' uniforme
void HdPar_For(HdParFunc *fn, void *ctx, int n);
// the same with at most that many threads besides the game's (0 = none): a
// small job costs less than waking them all up
void HdPar_ForMax(HdParFunc *fn, void *ctx, int n, int helpers);

#endif  // ZELDA3_HD_PAR_H_
