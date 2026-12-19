# Houston Tracker GBA (MVP)

Tracker musical homebrew pour Game Boy Advance, inspiré de **Houston Tracker 2**
d'utz / irrlicht project (licence BSD révisée). Adaptation indépendante, sans
endorsement de l'auteur original, utilisant les **canaux PSG natifs** de la GBA
(2 carrés à duty variable, 1 onde programmable, 1 bruit). Aucun asset Nintendo :
seul le bloc d'en-tête standard vérifié par le BIOS est présent, comme tout
homebrew GBA. Graphismes et compagnon virtuel originaux.

Cibles : linker **SuperCard GBA** (temps d'attente ROM prudents, sauvegarde SRAM)
et émulateur **mGBA sur PS Vita**.

Nouveautés de cette version : typographie pixel **8×12** grasse dessinée à la
main, écran pattern en fenêtre défilante de **8 pas** suivant le curseur et la
ligne de lecture, et compagnon dinosaure en 4 stades (**DINOEUF**,
**MINIDINO**, **DINOSAUR**, **MEGADINO**).

## Captures d'écran

![Écran titre](captures/01-titre.svg)

![Écran pattern pendant la lecture](captures/02-pattern-lecture.svg)

![Compagnon virtuel](captures/04-compagnon.svg)

![Aide](captures/05-aide.svg)

Compagnon dinosaure, les 4 stades et le sommeil :

![Stade 1 : DINOEUF](captures/06-compagnon-stade1.svg)

![Stade 2 : MINIDINO](captures/07-compagnon-stade2.svg)

![Stade 3 : DINOSAUR](captures/08-compagnon-stade3.svg)

![Stade 4 : MEGADINO](captures/09-compagnon-stade4.svg)

![Compagnon endormi](captures/10-compagnon-sommeil.svg)

![Aide](captures/05-aide.svg)

## Commandes

| Touche | Action |
|---|---|
| Croix | Déplacer le curseur |
| A + Haut/Bas | Note ±1 demi-ton (sur la colonne param : valeur ±1) |
| A + Gauche/Droite | Octave ±1 (param : ±4) |
| A (relâcher) | Écouter la case |
| B (relâcher) | Effacer la case |
| A + B | Note off (`---`) |
| B + L/R | Pattern précédent / suivant |
| L / R | Écran Tracker / Song / Compagnon |
| Start | Lecture / stop |
| Select | Aide / À propos |

Écran **Pattern** : fenêtre défilante de 8 pas (sur les 16 du pattern) qui
suit le curseur et la ligne de lecture, avec barre de défilement indiquant la
position de la fenêtre dans le pattern.

Écran **Song** : tempo BPM (60–240), mode SONG (séquence) ou LOOP PAT,
longueur de séquence (1–16), ordre des patterns (16 patterns de 16 pas).
A + Haut/Bas modifie, A sur une case de séquence ouvre le pattern en édition.

Canal **BRUIT** : `KICK`, `SNR`, `HAT`, `OPEN` (presets batterie par
enveloppe et fréquence de bruit). Colonne param en hexadécimal : duty (SQ1/SQ2),
forme d'onde (WAV : triangle, scie, carré doux, pulse basse), accent (NOI).

## Compagnon virtuel

Petit dinosaure bipède pixel art original (dessin maison, aucun asset
Digimon), jaune/orange, museau, petites griffes, queue et ventre clair.
Visible en miniature dans l'en-tête du pattern (il danse pendant la lecture,
dort après 20 s d'inactivité), sur l'écran titre et en grand sur son écran
(L/R). Jauges faim / humeur / énergie qui évoluent avec le temps de
composition et de lecture ; **A** nourrir, **B** jouer. Il évolue en
4 stades de dinosaure selon l'XP musicale cumulée :

1. **DINOEUF** — l'œuf de dinosaure qui éclot ;
2. **MINIDINO** — le bébé dinosaure ;
3. **DINOSAUR** — le jeune dinosaure à crête rouge ;
4. **MEGADINO** — le grand dinosaure à corne et plaques dorsales.

Son état est sauvegardé en SRAM avec le morceau, format inchangé : les
anciennes sauvegardes gardent leur stade, qui devient le stade dinosaure
correspondant.

## Sauvegarde

SRAM (marqueur `SRAM_V113`), signature + checksum, chargement automatique au
démarrage si valide, sinon morceau de démonstration. Sauvegarde automatique
3 s après la dernière édition, au changement d'écran et à l'arrêt de lecture.
Sur SuperCard : penser à laisser le linker écrire la sauvegarde sur la carte SD
(retour au menu du linker) avant d'éteindre.

## Compilation

```sh
export PATH=/chemin/vers/arm-none-eabi-gcc/bin:$PATH
make            # -> files/HoustonTrackerGBA.gba (256 Kio)
```

Chaîne : arm-none-eabi-gcc seul (pas de devkitPro), code bare-metal
(`src/crt0.s`, `src/main.c`), police pixel originale 8×12 grasse dessinée à
la main pour la lisibilité (la GBA n'a pas de police système utilisable dans
le BIOS, chaque jeu embarque la sienne ; aucun asset Nintendo/SDK), générée
par `tools/gen_font.py` vers `src/font.h`, écran pattern en fenêtre
défilante de 8 pas suivant curseur et ligne de lecture, en-tête corrigé par
`tools/fix_header.py` (équivalent gbafix : complément + padding).

## Limites du MVP

- Pas d'effets par pas (slides, duty sweep, arpèges) ni d'instruments éditables
  au-delà du param hexadécimal ; enveloppes fixes par canal.
- Un seul morceau sauvegardé, pas d'export/import, pas de copie de pattern/bloc.
- Le compagnon est volontairement léger : pas de mini-jeu, évolution par XP seul.
- Rendu mode 4 double buffer (palette 8 bits) : dessin dans un tampon RAM, copie DMA vers la page cachée, bascule de page uniquement pendant le VBlank, aucun clignotement ni déchirure. Batterie : CPU halté entre les frames (IRQ VBlank + BIOS VBlankIntrWait, plus d'attente active sur VCOUNT) et redraw + DMA seulement quand l'écran change (touche, pas de lecture, animation, seconde du compagnon) au lieu de 60 fois par seconde ; timing d'entrée et de lecture inchangé (un sondage par VBlank).
- Testé en émulateur mGBA (démarrage, navigation, lecture, édition, sauvegarde
  SRAM) ; à valider sur SuperCard réelle (temps d'attente, écriture SRAM) et Vita.

## Licence

BSD révisée (3 clauses), voir `LICENSE`. Houston Tracker 2 est l'œuvre
d'utz / irrlicht project ; cette adaptation GBA est indépendante et sans
endorsement. La ROM compilée `.gba` n'est pas incluse dans ce dépôt
(binaire) : compilez-la avec `make`, ou récupérez-la en release.
