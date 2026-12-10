[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/J7W72B0EZ0)
# Zelda3 HD

A fork of [snesrev/zelda3](https://github.com/snesrev/zelda3) with a set of "HD" improvements inspired by *Link's Awakening* (Switch) and *Four Swords Adventures*, plus Italian support.
Everything is optional and can be turned on or off from the new in-game options menu (**Esc** or right stick click) or from the [launcher](https://github.com/ghost19880/Zelda-3-Launcher). The HD effects, smoothness above 60 Hz, dynamic lighting, the continuous world and fast transitions need the optimized PPU (`NewRenderer = 1`): without it they stay off.

> 🇮🇹 *Versione italiana più sotto.*

## What's new

**Gameplay and comfort**
- Quick and smooth transitions between areas and rooms: no loading pauses, Link keeps walking and the camera starts and stops gently.
- **Continuous world** (optional, outdoors): beyond the edge of an area you see the neighbouring areas, the camera follows Link past the edges and area changes are instant. Cut bushes and grass, lifted rocks, shovel holes and defeated enemies stay as you left them while you remain outdoors. Death Mountain and the lowlands below it are not shown together (the edge between them works like the edge of the world), and the Lost Woods fog covers the whole screen. Screen-wide effects (Bombos, Ether and Quake, darkening and flashes, rain) cover everything you see, neighbouring areas included.
  - The whole world is active: every area of the current world moves at the same time, also far away and off screen, and all its enemies are present from the start (only the areas near the view are drawn).
  - Every enemy lives in its own "screen", as on the SNES (192 pixels to the sides, 176 above and below): it notices Link only inside it, and without Link it never strays farther than that from its starting point. Enemies that lose Link off screen go back to their place; when Link is more than 3 screens away, enemies he hurt or alerted are back at full health and defeated enemies come back.
  - Beyond the edge: enemies chasing Link follow him into the next area, flying enemies and projectiles cross the borders, fire spreads from one area to another, falling rocks keep falling past the edge and arrows stuck in walls stay where they hit. Flyers that never stop chasing (the Dark World raven, bees, the awake vulture) give up after a while once Link leaves their area and fly away.
- Interpolation on displays above 60 Hz: the scenery moves smoothly between frames.
- In-game options menu with key and gamepad remapping, drawn with the frames of the inventory and grouped like the launcher (Graphics, Game, Items, Audio, Controls, Saves); options that can't be changed right now are hidden. Settings are written back to `zelda3.ini` keeping its comments.
- Quick save slots in the options menu.
- **Improved world map** (optional): free scrolling, crosshair, up to 24 personal markers saved per save file, Y recenters on Link, hold B to scroll faster.
- **Progressive map** (optional): the world map starts covered by clouds and is revealed one area at a time where Link goes; the explored areas are stored in the save file.
- **Improved dungeon map** (optional): faster floor switching and the dungeon name at the top.
- **Modern dungeon map** (optional): the dungeon map in HD in the style of the modern item menu. The floors are listed on the left with the pulsing cursor, Link's face next to his floor and the boss skull next to the boss floor; the rooms are the original ones, pixel for pixel. Up/Down change floor, and the map, the compass and the big key sit under the map (they are no longer on the Quest page). It opens with X like the original map; with an item on X it is the third page of the item menu, after Items and Quest.
- Items assigned to X, L and R shown in the HUD; faster dialogue text while holding A or B.
- **Controller rumble** (optional, off, light, medium or strong; as in *Four Swords Adventures*, measured on the game: half a second, one second or a second and a half): bombs and the Super Bomb (the strongest), damage (longer from a heart up; burns from the flames do not vibrate), Pegasus Boots crashes, landing after a jump or a fall, hammer blows (longer when charged), the Hookshot hooking on (the lightest), bosses (the defeat; not every hit, as in FSA; light when a boss shakes the ground: Ganon and his bat landing, the last Armos Knight crushing, Arrghus crashing down from the ceiling, the Lanmolas coming out, Kholdstare's falling ice), falling rocks landing, the three medallions (once, at the start, like damage of a heart), the opening of Misery Mire and Turtle Rock (strong, as long as the screen shakes). Explosions, falling rocks and ice and the bosses landing vibrate by distance: strongest right on Link, weaker and shorter farther away, not at all off screen.
- **Rewind** (key M, as in the emulators): while the key is held the game goes back at normal speed, up to one minute (the rewind of the SNES Classic and of Nintendo Switch Online); released, it goes on from there. The sound plays backwards with it, and every HD effect goes back too (rain, particles, water, light, fire, ice, burnt grass, the view, the enemies of the areas around and the memory of the continuous world); the same HD state is now kept in quick saves (older saves still load). The key is set in the launcher (Controls, Game Functions) or in the options menu (Controls); with no key nothing is kept.
- **Cheats** (section `[Cheats]` of `zelda3.ini`, all off by default): walk through walls, kill Link, fill hearts and magic and one small key work with their key only when turned on; one-hit kills and infinite life, magic, rupees, bombs and arrows.
- **Extended inventory** (optional): 6 columns like on GBA, with four separate bottles and the shovel and flute in separate slots.
- **Sword and items interact with the world** (optional, like the GBA version): every sword collects items, stronger swords cut signs and break pots, arrows break pots, the hammer breaks bushes and light rocks, the Magic Powder breaks bushes and pots, the Lantern hurts enemies, and the first magic item you get fills your magic.
- **Fire and ice** (optional): the Lantern and the Fire Rod set bushes and tall grass on fire, and the fire spreads; Bombos burns everything on screen. The Ice Rod and Ether freeze bushes and grass (frozen grass is slippery ice), and fire and ice cancel each other; fire slowly melts frozen water. Arrows of Link and of the enemies stuck in walls stay there instead of vanishing.
- **Dungeon names** (optional): entering a dungeon from its main door shows its name, as on GBA (with "Level N" in the Dark World).
- Optional: up to 5 bombs at once and an extra flute travel point (9) on top of Death Mountain. More room for Link's weapons and items on screen.
- **Gold Medicine** (optional, from *BS Zelda: Ancient Stone Tablets*): a fourth cauldron in the Magic Shop, 50 rupees, one medicine per day (resets at midnight). Refills life and magic, and for 10 minutes the Spin Attack recharges in half the time.
- **Boomerang like *Four Swords Adventures*** (optional): hold the button that threw it and the boomerang waits in mid-air at the end of its flight, then comes back when you let go; while it flies or waits it leaves a trail of fading copies, as far apart and as long as in FSA.
- **Enchanted rocks** (optional, like the GBA version): entering an area, sometimes a small rock sparkles; hit it with the sword for a few seconds and it drops rupees and then green bombs.
- **Map like *A Link Between Worlds*** (optional): the map has the shortcuts of *A Link Between Worlds*, for example the clearing south of the castle lake, in the Light and Dark World.
- **Dark World shops as on GBA** (optional): the ruined house of the Village of Outcasts is a shop with a Bee, a fairy and the Golden Bee, which the shopkeeper sells only after seeing one in Link's bottle; the shop of the Red Shield sells the Fighter's Shield in place of the Bee.
- **Music as in *A Link Between Worlds*** (optional): Zelda's Lullaby and the Dark World Death Mountain theme go on with their longer part instead of the short ending.
- **Title "Triforce of the Gods"** (optional): the title screen shows the Japanese title instead of "A Link to the Past" ("La Triforza delle Dee" in Italian).
- **Triforce room:** Link holding the Triforce up stays in front of it, as on the GBA; the ending scenes and their music keep the timing of the SNES game.
- The options menu, the button hints and the messages are in Italian or English depending on the language; in Italian the Start menu (item names, actions, headers) is translated too, and the HUD and dungeon map read VITA, MAPPA and LIVELLO with floors written as on GBA (PT, 1ºP, PS1). The file select, "Nintendo presenta", the ending captions, the adventure story in the credits and "Fine" are in Italian too, like on GBA (the staff stays in English).
- With the major bug fixes the Cane of Somaria no longer makes a new block while the old one is bursting (holding Y brings it out as soon as it ends); skipping the intro works after 3.4 seconds like the European version.
- **Various GBA fixes** (optional, [list of all the fixes on the wiki](https://github.com/ghost19880/zelda3/wiki/Bug-fixes)): small differences of the GBA version. All the soldiers of the intro carry the trident, the void under the Misery Mire pits and floor grating has a dark green pattern instead of black. Mothula takes damage from the Golden Sword and the Tempered Sword spin attack, Kholdstare's shell fades completely, the super bomb swells, Ganon's Tower stairs, sounds for pits, the Great Fairy's harp only the first time, the item floats in the fairy fountain, the maidens' messages page by page (each page is erased from left to right) with slow text sped up by a button, Eyegores in the Turtle Rock cave and the spin attack also cuts the grass under Link. The item menu also closes with A and B, and in the graveyard Link can hop down over the two posts beside the hammer pegs.
- **Modern HUD** (optional): hearts and a thin magic bar top left (half as long until the magic is upgraded), Y/A/B buttons top right like on the controller (the controller sold with that language: the purple and lavender North American one with English (US), French (CA) and Redux, the coloured Super Famicom and European one with the others) with the item (and its ammo), the sword and the action of the A button (Talk, Read, Open, Lift, Grab, Pull, Throw, Dash, Swim), rupees and dungeon keys bottom left, and top center the timer (dropped super bomb, shovel game) as mm:ss.cc and the dungeon floor when it changes, on a transparent band. Like the original HUD it stays during dialogues and the Start menu pushes it down as it slides in.

**Graphics**
- Sharp dialogue text drawn on top of any shader, or **modern dialogue text** (optional): light upright letters on a translucent dark band instead of the original box, also in the story of the intro (the Continue / Save and Quit menu stays original).
- Dynamic lighting: warm glow around torches, braziers, lava and fire (also the hobo's campfire, burning bushes and the fire of enemies such as Trinexx and Ganon's bats), a soft glow over warp tiles, the red light of Mothula's beam; dark rooms lit by the Lantern and by the torches you light.
- **Realistic water and waterfalls** (optional, like *Four Swords Adventures*): depth, foam along the shores and around rocks, a moving surface and currents, flowing waterfalls with foam and mist at their base, also in the Dark World and in dungeons (deep dungeon water stays see-through, as in the original). Mirror and warp ripples and the whirlpool mosaic cover the HD effects too.
- **Room below in pits** (optional): dungeon pits show the room below, in the shade and with depth, instead of black.
- **Heat and flames** (optional): embers rising from torches, braziers, fire and lava, and the air shimmering above lava.
- Light rays and dust from windows, glow behind items Link holds up (not behind heart containers), denser rain with soft lightning, Lost Woods and Skull Woods fog made of soft drifting clouds in the original three shades (off by default, like the rain).
- Aspect ratios 16:9, 16:10, 3:2 and 18:9 (`ExtendedAspectRatio`); in the wide ones enemies appear outside the side bands, not inside them (without `unchanged_sprites`).
- Widescreen also in special areas (Zora's Domain...), while scrolling between dungeon rooms and in the light circle of the Desert Palace prayer.
- With widescreen the original HUD splits to the two edges (magic and item boxes on the left, counters and life on the right, same margin as the modern HUD), also on the black bands of narrow rooms; X, L and R get their own item boxes next to Y (in 4:3 in a row under the counters). The Ocarina bird crosses the whole wide screen.
- *Fewer flashes (VC)* matches the 3DS Virtual Console ROM (softer white flashes, dimmer title sword, steady flashing floors, slower Ether). *Fewer flashes (GBA)* follows the GBA version: enemies that are hit shake and turn grey for a moment instead of flashing through the colours (Kholdstare too when it splits, and the electric Buzz Blob), steady Mad Batter colours, one white flash on the title, slow lightning on the roof of Ganon's Tower (Agahnim's second room) and on the Dark World Death Mountain, rain lightning of the prologue like the GBA, slower blinking of the selected number on the flute map, the barrier of Ganon's Tower pulsing smoothly as on the GBA. With either of them improved rain and lightning is off.
- Blurred game behind the inventory, dialogues and menus, soft shadows under characters and enemies, a soft circle transition, on-screen button hints in the inventory (once the menu has finished sliding) and on the maps, and an autosave icon.
- **Four Swords Adventures look** (`shaders/foursword`): crisp pixels, a diagonal brush texture anchored to the world (not on water), soft drop shadows, glow on bright areas and cloud shadows drifting over sunny outdoor areas (one big and one small hand-drawn cloud shape, sized like the ones in Four Swords Adventures, moving at their speed). HUD and characters stay untouched, and so do the crystals, the pendants and the maiden's crystal scene.
- 
<img width="500" height="281" alt="1" src="https://github.com/user-attachments/assets/19eab9e1-434d-43e4-90c5-94d5687f567f" /><img width="500" height="281" alt="2" src="https://github.com/user-attachments/assets/21cb7b08-5f86-418b-8358-69e9ede154ad" />
<img width="500" height="281" alt="3" src="https://github.com/user-attachments/assets/3ec82cdd-2d1d-4b87-9434-9c76fadb321a" /><img width="500" height="281" alt="4" src="https://github.com/user-attachments/assets/6c454737-e0ee-4412-bda1-60fc1925549a" />


**Language**
- Italian: the dialogue font gains accented letters; the translation itself lives in a separate repository, [zelda3-italiano](https://github.com/ghost19880/zelda3-italiano), and is downloaded by the launcher.

## Getting started

The easiest way is the [Zelda 3 Launcher (HD fork)](https://github.com/ghost19880/Zelda-3-Launcher/releases): download it, point it to your US ROM and it downloads and builds everything (and, if you choose Italian, the translation). The first `zelda3.ini` it creates has the improvements turned off: you choose which ones to use in **Settings**.

To build by hand follow the steps of the original project below; `build_msvc.bat` is also included for Visual Studio Build Tools. The HD options are documented in `zelda3.ini`.

## Versione italiana

Fork di [snesrev/zelda3](https://github.com/snesrev/zelda3) con una serie di migliorie "HD" ispirate a *Link's Awakening* per Switch e a *Four Swords Adventures*, più il supporto all'italiano. Ogni miglioria si attiva o disattiva dal nuovo menu opzioni nel gioco (**Esc** o clic della levetta destra) oppure dal [launcher](https://github.com/ghost19880/Zelda-3-Launcher). Effetti HD, fluidità oltre i 60 Hz, illuminazione dinamica, mondo continuo e transizioni rapide richiedono la PPU ottimizzata (`NewRenderer = 1`): senza restano spenti.

- **Mondo continuo** (facoltativo, all'aperto): oltre il bordo di un'area si vedono le aree vicine, la telecamera segue Link oltre i bordi e il cambio d'area è istantaneo. Cespugli ed erba tagliati, sassi sollevati, buche e nemici sconfitti restano come li hai lasciati finché resti all'aperto. Il Monte Morte e la pianura sotto di lui non si vedono insieme (il confine fra le due fa da fine del mondo) e la nebbia del Bosco Perduto copre tutto lo schermo. Tutto il mondo è attivo: ogni area del mondo in cui si trova Link si muove insieme alle altre, anche lontano e fuori dallo schermo, con tutti i suoi nemici presenti fin dall'inizio (si disegnano solo le aree vicine alla vista). Ogni nemico vive nella sua "schermata", come sullo SNES (192 pixel ai lati, 176 sopra e sotto): nota Link solo lì dentro e senza Link non si allontana di più dal suo punto di partenza. Chi perde Link fuori dallo schermo torna al suo posto; con Link a più di 3 schermate, i nemici feriti o messi in allarme tornano con la vita piena e quelli sconfitti ricompaiono. Oltre il bordo: chi insegue Link lo segue nell'area dopo, nemici volanti e colpi passano i confini, il fuoco si propaga da un'area all'altra, i sassi che cadono continuano oltre il bordo e le frecce piantate nei muri restano. I volatili che inseguono Link senza fermarsi (il corvo del Mondo delle Tenebre, le api, l'avvoltoio sveglio) dopo un po' che Link è uscito dalla loro area rinunciano e volano via.
- **HUD moderno** (facoltativo): cuori e magia a sinistra (barra lunga la metà finché la magia non è potenziata), tasti Y/A/B a destra come sul controller (il controller venduto con quella lingua: quello nordamericano viola e lilla con inglese (US), francese (CA) e Redux, quello colorato Super Famicom ed europeo con le altre) con oggetto, spada e la scritta dell'azione del tasto A (Parla, Leggi, Apri, Solleva…), rupie e chiavi in basso a sinistra, e in alto al centro, su una fascia trasparente, il contatore (super bomba posata, gioco della pala) in mm:ss.cc e il piano del labirinto quando cambia. Come l'HUD originale resta nei dialoghi e il menu Start lo spinge giù mentre scende.
- **Spada e oggetti interagiscono con l'ambiente** (facoltativo, come su GBA): ogni spada raccoglie gli oggetti, le spade più forti tagliano i cartelli e rompono i vasi, le frecce rompono i vasi, il martello rompe cespugli e rocce chiare, la Polvere Magica rompe cespugli e vasi, la Lanterna ferisce i nemici e il primo oggetto magico riempie la magia.
- **Fuoco e ghiaccio** (facoltativo): Lanterna e Bacchetta del Fuoco incendiano cespugli ed erba alta e il fuoco si propaga; il Medaglione della Fiamma brucia tutto lo schermo. La Bacchetta del Ghiaccio e il Medaglione dell'Etere congelano cespugli ed erba (l'erba congelata è ghiaccio che fa scivolare); fuoco e ghiaccio si annullano e il fuoco scioglie piano l'acqua ghiacciata. Le bombe esplodono a catena e quelle toccate dall'erba in fiamme, dalla fiamma della Lanterna o dal colpo della Bacchetta del Fuoco esplodono subito; sotto la pioggia il fuoco non attecchisce e la miccia si spegne in uno sbuffo, come in *Ancient Stone Tablets*. Le frecce di Link e dei nemici piantate nei muri restano lì invece di sparire.
- **Acqua e cascate realistiche** (facoltativo, come in *Four Swords Adventures*): profondità, schiuma lungo le rive e attorno ai sassi, superficie che si muove e correnti, cascate che scorrono con schiuma e nebbia alla base, anche nel Mondo delle Tenebre e nei labirinti (l'acqua profonda dei labirinti resta trasparente come nell'originale). Le onde dello specchio e dei teletrasporti e il mosaico del mulinello coprono anche gli effetti HD.
- **Inventario esteso** (facoltativo): 6 colonne come su GBA, con quattro ampolle separate e pala e flauto in posti separati.
- **Mappa migliorata** (facoltativa): fino a 24 segnalini, Y torna su Link, B tenuto premuto scorre più veloce; **mappa dei labirinti migliorata** (facoltativa) con cambio di piano più rapido e il nome del labirinto in alto; **mappa dei labirinti moderna** (facoltativa): la mappa del labirinto in HD come il menu oggetti moderno, con i piani a sinistra e il cursore che pulsa, il volto di Link accanto al suo piano e il teschio del boss accanto al piano del boss, le stanze dell'originale pixel per pixel, Su/Giù per cambiare piano e mappa, bussola e chiave grande sotto la mappa (non più nella pagina Avventura); si apre con X come la mappa originale, con un oggetto su X è la terza pagina del menu oggetti, dopo Strumento e Avventura; **mappa progressiva** (facoltativa): la mappa del mondo parte coperta dalle nuvole e si scopre un'area alla volta dove passa Link; le aree esplorate si salvano nella partita.
- **Nomi dei labirinti** (facoltativo): entrando dalla porta principale compare il nome del labirinto, come su GBA (con "Livello N" nel Mondo delle Tenebre).
- Facoltativi: fino a 5 bombe insieme e un punto di volo in più (9) in cima al Monte Morte. Più posto sullo schermo per armi e oggetti di Link.
- **Pozione d'oro** (facoltativa, da *BS Zelda: Le Antiche Tavole di Pietra*): un quarto calderone nella Bottega Magica, 50 rupie, una pozione al giorno (si resetta a mezzanotte). Riempie vita, magia e per 10 minuti l'attacco rotante si ricarica in metà tempo.
- **Boomerang come *Four Swords Adventures*** (facoltativo): tenendo premuto il tasto che l'ha lanciato il boomerang resta fermo a mezz'aria a fine corsa e torna quando lo lasci; mentre vola o aspetta lascia una scia di copie che svaniscono, distanti e lunga come in FSA.
- **Rocce incantate** (facoltative, come su GBA): entrando in un'area a volte una roccia piccola brilla; colpita con la spada per qualche secondo lascia cadere rupie e poi bombe verdi.
- **Mappa come *A Link Between Worlds*** (facoltativa): la mappa ha le scorciatoie di *A Link Between Worlds*, per esempio la radura a sud del lago del castello, nel Mondo della Luce e delle Tenebre.
- **Negozi del Mondo delle Tenebre come su GBA** (facoltativi): la casa in rovina del Villaggio dei Reietti è un negozio con un'Ape, una fata e l'Ape d'oro, che il negoziante vende solo dopo averne vista una in un'ampolla di Link; il negozio dello Scudo Rosso vende lo Scudo del Guerriero al posto dell'Ape.
- **Musiche come *A Link Between Worlds*** (facoltative): la ninnananna di Zelda e il tema del Monte della Morte nel Mondo delle Tenebre proseguono con la loro parte più lunga invece del finale breve.
- **Titolo "La Triforza delle Dee"** (facoltativo): nella schermata del titolo compare il titolo giapponese al posto di "A Link to the Past" ("Triforce of the Gods" nelle altre lingue).
- **Stanza della Triforza:** Link che solleva la Triforza resta davanti a lei, come su GBA; le scene del finale e la loro musica hanno i tempi del gioco SNES.
- **Riavvolgi** (tasto M, come negli emulatori): finché tieni premuto il tasto il gioco torna indietro a velocità normale, fino a un minuto (come il riavvolgimento di SNES Mini e Nintendo Switch Online); lasciato il tasto riprende da lì. Anche il suono va al contrario, e tornano indietro tutti gli effetti HD (pioggia, particelle, acqua, luce, fuoco, ghiaccio, erba bruciata, vista, nemici delle aree vicine e memoria del mondo continuo); lo stesso stato HD ora resta anche nei salvataggi rapidi (quelli vecchi si caricano ancora). Il tasto si sceglie nel launcher (Controlli, Funzioni di gioco) o nel menu opzioni (Controlli); senza tasto non si tiene niente in memoria.
- **Gioco:** transizioni rapide e fluide tra aree e stanze (Link non si ferma), menu opzioni con rimappatura di tastiera e pad (con le cornici dell'inventario, diviso come il launcher in Grafica, Gioco, Oggetti, Audio, Controlli e Salvataggi; le opzioni che in quel momento non si possono cambiare sono nascoste), slot di salvataggio rapido, mappa del mondo interattiva con segnalini, oggetti sui tasti X, L e R (si vedono nell'HUD), testo più veloce, **vibrazione del controller** (facoltativa: leggera, media o forte, come in *Four Swords Adventures*, misurata sul gioco: mezzo secondo, un secondo o un secondo e mezzo: bombe e super bomba, le più forti, danni, più lunga da un cuore in su, ma non le bruciature delle fiamme, schianto con i Calzari di Pegaso, atterraggi, colpi di martello, più lunghi se caricati, aggancio dell'Arpione, la più leggera, boss: alla sconfitta, non a ogni colpo come in FSA, leggera quando un boss fa tremare il terreno: Ganon e il suo pipistrello che atterrano, l'ultimo Armos che schiaccia, Arrghus che piomba dal soffitto, le Lanmola che escono, il ghiaccio che cade di Kholdstare, rocce che cadono, i tre medaglioni, una volta all'inizio, come un danno da un cuore, apertura della Malapalude e della Rocca Tartaruga, forte per tutto il tempo in cui lo schermo trema; esplosioni, rocce e ghiaccio che cadono e boss che atterrano vibrano in base alla distanza: più forti addosso a Link, più deboli e brevi da lontano, niente fuori dallo schermo).
- **Grafica:** testo nitido nei dialoghi oppure **testo moderno** (facoltativo: lettere chiare su una fascia scura trasparente al posto del riquadro, anche nel racconto dell'introduzione; il menu Continua / Salva ed esci resta originale), stanza sotto le buche (facoltativa: nelle buche dei labirinti si vede la stanza di sotto, in ombra e con la profondità, invece del nero), illuminazione dinamica (torce, bracieri, lava e fuoco, anche il falò del vagabondo sotto il ponte, i cespugli in fiamme e il fuoco dei nemici come Trinexx e i pipistrelli di Ganon, una luce morbida sulle mattonelle di teletrasporto, la luce rossa del raggio di Tarmantula), effetto calore e fiamme (braci e aria che tremola sopra la lava), raggi del sole dalle finestre, bagliore degli oggetti ricevuti (non dei portacuori), pioggia e lampi migliorati, nebbia del Bosco Perduto e del Bosco d'Ossa fatta di nuvole morbide che scorrono, con le tre tonalità dell'originale (pioggia e nebbia spente di base), schermo largo anche nelle aree speciali, nello scorrimento tra le stanze e nel cerchio di luce della preghiera davanti al Castello di Sabbia, sfocatura dietro menu e dialoghi, ombre di personaggi e nemici, cerchio di transizione morbido, suggerimenti dei tasti, icona del salvataggio automatico, e lo shader in stile **Four Swords Adventures** (pennellate, ombre morbide, ombre di nuvole disegnate a mano, una grande e una piccola, grandi come quelle di Four Swords Adventures e alla loro velocità; cristalli, medaglioni e scena della fanciulla restano come l'originale).
- **Schermo largo:** l'HUD originale si divide sui due bordi (magia e riquadri degli oggetti a sinistra, contatori e vita a destra, alla stessa distanza dell'HUD moderno), anche sulle fasce nere delle stanze strette; X, L e R hanno un riquadro come Y (in 4:3 in fila sotto i contatori). L'uccello dell'Ocarina attraversa tutto lo schermo largo. *Meno flash VC* segue la ROM della Virtual Console 3DS (lampi bianchi più tenui, spada del titolo meno luminosa, pavimenti che non lampeggiano, Etere più lento); *Meno flash GBA* segue la versione GBA (i nemici colpiti tremano e diventano grigi per un momento invece di lampeggiare in tutti i colori, anche Kholdstare quando si divide e il Buzzblob elettrico, pipistrello pazzo con colori fissi, un solo lampo bianco nel titolo, lampi lenti sul tetto della Torre di Ganon, la seconda stanza di Agahnim, e sul Monte Morte del Mondo delle Tenebre, lampi della pioggia del prologo come su GBA, numero scelto della mappa dell'uccello che lampeggia più lento, barriera della Torre di Ganon che pulsa morbida come su GBA); con uno dei due acceso la pioggia e i lampi migliorati restano spenti.
- **Correzioni:** con le correzioni maggiori il Bastone di Somaria non crea un blocco nuovo mentre il vecchio esplode (tenendo Y esce appena finisce); con il salto dell'introduzione si salta dopo 3,4 secondi come nella versione europea.
- **Correzioni varie GBA** (facoltative, [elenco di tutte le correzioni sul wiki](https://github.com/ghost19880/zelda3/wiki/Bug-fixes)): piccole differenze della versione GBA. Tutti i soldati dell'introduzione hanno il tridente, il vuoto sotto le buche e la grata della Malapalude ha una trama verde scura invece del nero. Tarmantula prende danno dalla Spada d'Oro e dall'attacco rotante della Spada Temprata, il guscio di Kholdstare si dissolve fino in fondo, la super bomba si gonfia, scale della Torre di Ganon, suoni per le buche, arpa della Fata radiosa solo la prima volta, l'oggetto galleggia nella fontana della fata, messaggi delle fanciulle una pagina alla volta (ogni pagina si cancella da sinistra a destra) con il testo lento che accelera premendo un tasto, Statue di Igor nella grotta della Rocca Tartaruga, l'attacco rotante taglia anche l'erba sotto Link e nelle stanze buie la luce della Lanterna resta finché le torce non illuminano del tutto la stanza. Il menu degli oggetti si chiude anche con A e B, e nel cimitero Link può saltare giù oltre i due paletti accanto ai pioli.
- **Italiano:** font con le lettere accentate e menu Start tradotto (nomi degli oggetti, azioni, intestazioni), "VITA" nell'HUD, "MAPPA" e "LIVELLO" nella mappa dei labirinti con i piani scritti come su GBA (PT, 1ºP, PS1), selezione delle partite, "Nintendo presenta", didascalie del finale, storia dell'avventura nei titoli di coda e "Fine" in italiano come su GBA (lo staff resta in inglese); la traduzione è nel repository [zelda3-italiano](https://github.com/ghost19880/zelda3-italiano) e la scarica il launcher.

Per cominciare scarica il [launcher](https://github.com/ghost19880/Zelda-3-Launcher/releases), indica la ROM americana e premi *Scarica*: al resto pensa lui. Il primo `zelda3.ini` che crea ha le migliorie spente: scegli tu quali usare dalle **Impostazioni**.

---

*The original README of snesrev/zelda3 follows.*

# Zelda3

A reimplementation of Zelda 3.

Our discord server is: https://discord.gg/AJJbJAzNNJ

## About

This is a reverse engineered clone of Zelda 3 - A Link to the Past.

It's around 70-80kLOC of C code, and reimplements all parts of the original game. The game is playable from start to end.

You need a copy of the ROM to extract game resources (levels, images). Then once that's done, the ROM is no longer needed.

It uses the PPU and DSP implementation from [LakeSnes](https://github.com/elzo-d/LakeSnes), but with lots of speed optimizations.
Additionally, it can be configured to also run the original machine code side by side. Then the RAM state is compared after each frame, to verify that the C implementation is correct.

I got much assistance from spannerism's Zelda 3 JP disassembly and the other ones that documented loads of function names and variables.

## Additional features

A bunch of features have been added that are not supported by the original game. Some of them are: basic widescreen, shaders, 240 vertical res, hi-res mode7 map, MSU-1 audio, item switching, and over 30 bugfixes.

## Building

You must self-build for now. Steps for 64-bit Windows:<br>
(0) Download [Python](https://www.python.org/ftp/python/3.11.4/python-3.11.4-amd64.exe) and install with "Add to PATH" checked<br>
(1) Click the green button "Code > Download ZIP" on the github page and extract the ZIP<br>
(2) Place your USA rom named zelda3.sfc in that folder<br>
(3) Download [TCC](https://github.com/FitzRoyX/tinycc/releases/download/tcc_20230519/tcc_20230519.zip) and [SDL2](https://github.com/libsdl-org/SDL/releases/download/release-2.28.2/SDL2-devel-2.28.2-VC.zip) and extract each ZIP into the "third-party" subfolder<br>
(4) Double-click "get_python_libs.bat" in the main dir.<br>
(5) Double-click "extract_assets.bat" in the main dir. This will create zelda3_assets.dat.<br>
(6) Double-click "run_with_tcc.bat" in the main dir. This will create zelda3.exe and run it.<br>
(7) Configure with zelda3.ini in a text editor like notepad++<br>

For other platforms and compilers, see: https://github.com/snesrev/zelda3/blob/main/BUILDING.md

## Usage and controls

The game supports snapshots. The joypad input history is also saved in the snapshot. It's thus possible to replay a playthrough in turbo mode to verify that the game behaves correctly.

The game is run with `./zelda3` and takes an optional path to the ROM-file, which will verify for each frame that the C code matches the original behavior.

| Button | Key         |
| ------ | ----------- |
| Up     | Up arrow    |
| Down   | Down arrow  |
| Left   | Left arrow  |
| Right  | Right arrow |
| Start  | Enter       |
| Select | Right shift |
| A      | X           |
| B      | Z           |
| X      | S           |
| Y      | A           |
| L      | C           |
| R      | V           |

The keys can be reconfigured in zelda3.ini

Additionally, the following commands are available (the cheat keys W, Shift+W, O, Ctrl+E and Ctrl+K work only when the cheat is turned on in `[Cheats]`):

| Key | Action                |
| --- | --------------------- |
| Tab | Turbo mode |
| M   | Rewind (while held) |
| W   | Fill health/magic     |
| Shift+W   | Fill rupees/bombs/arrows     |
| Ctrl+E | Reset            |
| P   | Pause (with dim)                |
| Shift+P   | Pause (without dim)                |
| Ctrl+Up   | Increase window size                |
| Ctrl+Down   | Decrease window size                |
| T   | Toggle replay turbo mode  |
| O   | Set dungeon key to 1  |
| Ctrl+K | Kill Link  |
| K   | Clear all input history from the joypad log  |
| L   | Stop replaying a shapshot  |
| R   | Toggle between fast and slow renderer |
| F   | Display renderer performance |
| F1-F10 | Load snapshot      |
| Alt+Enter | Toggle Fullscreen     |
| Shift+F1-F10 | Save snapshot |
| Ctrl+F1-F10 | Replay the snapshot |
| 1-9 | Load a dungeons playthrough snapshot |
| Ctrl+1-9 | Run a dungeons playthrough in turbo mode |


## License

This project is licensed under the MIT license. See 'LICENSE.txt' for details.
