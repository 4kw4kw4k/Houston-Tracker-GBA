/*
 * Houston Tracker GBA - MVP
 * A Game Boy Advance homebrew music tracker inspired by Houston Tracker 2
 * by utz / irrlicht project (revised BSD license). This is an independent
 * adaptation using the GBA native PSG channels; it is not endorsed by the
 * original author. Original code and graphics for this port: see README.
 *
 * Targets: SuperCard GBA linker (slow ROM, SRAM save) and mGBA on PS Vita.
 */
#include "font.h"
#include "notes.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef volatile u16 vu16;
typedef volatile u32 vu32;
typedef volatile u8 vu8;

#define REG_DISPCNT   (*(vu16*)0x04000000)
#define REG_DISPSTAT  (*(vu16*)0x04000004)
#define REG_VCOUNT    (*(vu16*)0x04000006)
#define REG_IE        (*(vu16*)0x04000200)
#define REG_IF        (*(vu16*)0x04000202)
#define REG_IME       (*(vu16*)0x04000208)
#define REG_KEYINPUT  (*(vu16*)0x04000130)
#define REG_WAITCNT   (*(vu16*)0x04000204)
#define REG_DMA3SAD   (*(vu32*)0x040000D4)
#define REG_DMA3DAD   (*(vu32*)0x040000D8)
#define REG_DMA3CNT   (*(vu32*)0x040000DC)
#define VRAM          ((vu16*)0x06000000)
#define SRAM          ((vu8*)0x0E000000)

/* Save-type marker scanned by emulators / flashcarts. */
static const char SAVE_TYPE[] = "SRAM_V113";
const char *save_type_ref = SAVE_TYPE;

#define KEY_A      0x0001
#define KEY_B      0x0002
#define KEY_SELECT 0x0004
#define KEY_START  0x0008
#define KEY_RIGHT  0x0010
#define KEY_LEFT   0x0020
#define KEY_UP     0x0040
#define KEY_DOWN   0x0080
#define KEY_R      0x0100
#define KEY_L      0x0200
#define KEY_DIRS   (KEY_RIGHT|KEY_LEFT|KEY_UP|KEY_DOWN)

#define RGB(r,g,b) ((u16)((r) | ((g)<<5) | ((b)<<10)))
/* Mode 4 (8-bit paletted, double buffered): drawing colors are palette
   indices, uploaded once to BG palette RAM. Page flipping during VBlank
   replaces the old mode 3 single-buffer full-frame DMA, whose copy ran
   past VBlank into active display and tore/flickered. */
#define COL_BG     0
#define COL_PANEL  1
#define COL_PANEL2 2
#define COL_TEXT   3
#define COL_DIM    4
#define COL_ACCENT 5
#define COL_PINK   6
#define COL_YELLOW 7
#define COL_CURSOR 8
#define COL_PLAY   9
#define COL_BEAT   10
static const u16 PALETTE[20] = {
    RGB(1,2,6), RGB(3,5,13), RGB(7,10,20), RGB(31,31,31), RGB(17,20,26),
    RGB(6,30,18), RGB(31,13,20), RGB(31,28,4), RGB(31,19,2), RGB(9,19,29),
    RGB(4,6,14), RGB(31,24,10), RGB(31,23,5), RGB(31,20,4), RGB(31,17,3),
    RGB(3,2,1), RGB(27,13,3), RGB(31,30,25), RGB(25,8,4), RGB(0,12,10)
};
#define PALRAM ((vu16*)0x05000000)

#define NPAT 16
#define NSTEPS 16
#define NCH 4
#define NOTE_OFF 0xFF

/* cell: [0]=note 0 empty, 1..60 note, 0xFF off (noise: 1..4 drum preset)
         [1]=param (duty / wave preset / drum accent), hex digit */
static u8 patterns[NPAT][NSTEPS][NCH][2];
static u8 sequence[16];
static u8 seq_len = 2;
static u8 song_mode = 1;          /* 1 = follow sequence, 0 = loop pattern */
static u8 bpm = 132;

static u8 screen;                 /* 0 title 1 tracker 2 song 3 pet */
static u8 help_on;
static u8 edit_pat;
static u8 cur_row, cur_col;       /* col 0..7 : channel*2 + subfield */
static u8 song_cur;               /* 0 bpm 1 mode 2 len 3..18 sequence */
static u8 playing;
static u8 play_step, play_seq;
static int step_acc;
static u32 frame_count;
static u32 last_activity;
static u8 save_dirty;
static u32 save_at;
static u8 loaded_save;
static u8 a_edited, b_chord;

/* ---- virtual pet ---- */
static u8 pet_hunger = 70, pet_happy = 70, pet_energy = 80;
static u32 pet_xp;                /* musical activity points */
static u8 pet_stage;              /* 0..3 */
static u8 pet_msg;                /* transient message id */
static u32 pet_msg_until;
static u8 pet_sleeping;

static u8 fb[240 * 160];

/* ---------- tiny libc ---------- */
void *memset(void *d, int c, unsigned n) {
    u8 *p = (u8*)d; while (n--) *p++ = (u8)c; return d;
}
void *memcpy(void *d, const void *s, unsigned n) {
    u8 *dp = (u8*)d; const u8 *sp = (const u8*)s;
    while (n--) *dp++ = *sp++; return d;
}

/* ---------- drawing ---------- */
static void rect(int x, int y, int w, int h, u8 c) {
    int i, j;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > 240) w = 240 - x;
    if (y + h > 160) h = 160 - y;
    {
        u32 pat = (u32)c | ((u32)c << 8) | ((u32)c << 16) | ((u32)c << 24);
        for (j = 0; j < h; j++) {
            u8 *row = fb + (y + j) * 240 + x;
            i = 0;
            /* unaligned head, then 4 pixels per store */
            while (i < w && ((u32)(row + i) & 3)) row[i++] = c;
            while (i + 4 <= w) { *(u32*)(row + i) = pat; i += 4; }
            while (i < w) row[i++] = c;
        }
    }
}
static void frame_rect(int x, int y, int w, int h, u8 c) {
    rect(x, y, w, 1, c); rect(x, y + h - 1, w, 1, c);
    rect(x, y, 1, h, c); rect(x + w - 1, y, 1, h, c);
}
static void frame_thick(int x, int y, int w, int h, u8 c) {
    frame_rect(x, y, w, h, c);
    frame_rect(x + 1, y + 1, w - 2, h - 2, c);
}
/* Bold pixel font 8x12 (see font.h), advance 9: 26 chars per line. */
static void text(int x, int y, const char *s, u8 c) {
    while (*s) {
        unsigned ch = (u8)*s++;
        if (ch >= 32 && ch < 127 && x + 8 <= 240 && y >= 0 && y + 12 <= 160) {
            const u8 *g = FONT[ch - 32];
            int i, j;
            for (j = 0; j < 12; j++) {
                u8 bits = g[j];
                u8 *row = fb + (y + j) * 240 + x;
                for (i = 0; i < 8; i++)
                    if (bits & (0x80 >> i)) row[i] = c;
            }
        }
        x += 9;
    }
}
static void text_sp(int x, int y, const char *s, u16 c, int adv) {
    while (*s) {
        unsigned ch = (u8)*s++;
        if (ch >= 32 && ch < 127 && x + 8 <= 240 && y >= 0 && y + 12 <= 160) {
            const u8 *g = FONT[ch - 32];
            int i, j;
            for (j = 0; j < 12; j++) {
                u8 bits = g[j];
                u8 *row = fb + (y + j) * 240 + x;
                for (i = 0; i < 8; i++)
                    if (bits & (0x80 >> i)) row[i] = c;
            }
        }
        x += adv;
    }
}
static void text_big(int x, int y, const char *s, u16 c, int scale) {
    while (*s) {
        unsigned ch = (u8)*s++;
        if (ch >= 32 && ch < 127) {
            const u8 *g = FONT[ch - 32];
            int i, j;
            for (j = 0; j < 12; j++)
                for (i = 0; i < 8; i++)
                    if (g[j] & (0x80 >> i))
                        rect(x + i * scale, y + j * scale, scale, scale, c);
        }
        x += 9 * scale;
    }
}
static char hexd(int v) { return "0123456789ABCDEF"[v & 15]; }
static void text_hex2(int x, int y, int v, u8 c) {
    char s[3]; s[0] = hexd(v >> 4); s[1] = hexd(v); s[2] = 0;
    text(x, y, s, c);
}
static void text_dec(int x, int y, int v, u8 c) {
    char s[8]; int i = 0;
    if (v == 0) { text(x, y, "0", c); return; }
    while (v > 0 && i < 7) { s[i++] = '0' + v % 10; v /= 10; }
    s[i] = 0;
    /* reverse in place */
    { int a = 0, b = i - 1; while (a < b) { char t = s[a]; s[a] = s[b]; s[b] = t; a++; b--; } }
    text(x, y, s, c);
}
static void text_dec2(int x, int y, int v, u8 c) {
    char s[3]; s[0] = '0' + (v / 10) % 10; s[1] = '0' + v % 10; s[2] = 0;
    text(x, y, s, c);
}

/* ---------- pet sprites: original little dinosaur, 32x24 ----------
   K outline, Y amber body, O orange shade, C cream belly/jaw,
   R rust crest/stripes, E teal eye, W claws/teeth. */
static const char *PET_SPR[4][24] = {
  { /* stage 0 : dino egg hatching */
    "...............KKK..............",
    "..............KRRYK.............",
    "............KKYYYRYKK...........",
    "...........KYYYYYYYYYK..........",
    "..........KYYYYYYYYYYYK.........",
    ".........KYWEYYYYYYYYYYK........",
    "........KYYEEYYYYYYYYYYK........",
    ".......KKYYEEYYYYYYYYYYK........",
    "......KYYYYYYYYYYYYYYYYK........",
    "......KKKKKKKKKKYYYYYYK.........",
    "......KCCCCCCCCCYYYYYK..........",
    ".......KKKCCCCCCKYYYYCKK........",
    "......KKKYKYYYKKYKYCCKKKKK......",
    ".....K.KCCCYYYYCCCKCKCCCCKKK....",
    "......KCCCYYYYCCCCCKCCCCCCK.....",
    ".....KCCCWYYYCCCCCCCCCCCCCCK....",
    ".....KCCCCWYCCCCCCCCCCCCCCCK....",
    ".....KCCCCRRCCCCCCCCCCCCCCCK....",
    ".....KCCCRRRRCCCCCCCCCCCCCCK....",
    "......KCCCRRCCCCCCCCRRCCCCK.....",
    ".......KCCCCCCCCCCCRRRRCCK......",
    "........KKCCCCCCCCCCRRCKK.......",
    "..........KKCCCCCCCCCKK.........",
    "............KKKKKKKKK..........."
  },
  { /* stage 1 : baby dino */
    "...........KKK..K...............",
    "..........RKRKRKK...............",
    ".........KKYYRKYRK..............",
    "......KKKKYYYYYYYYK.............",
    "......KWEYYYYYYYYK..............",
    ".....KYEEYYYYYYYYYK.............",
    "...KKYYEKYYYYYYYYYYK............",
    "..KYYYYYYYYYYYYYYYYK............",
    ".KYKYYYYYYYYYYYYYYYK............",
    ".KYYYYYYYYYYYYYYYYYYKK..........",
    ".KKKKKKKKKKKKYYYYYYYOOK.........",
    ".KCCWCCWCCWCCYYYYYYYOOOK........",
    "..KCCCCCCCCCCYYYYYYYOOOK........",
    "...KKKKKKYYYCKCYYYYYOOOOK.......",
    ".........KYCKOOCYYYYOOOOK.......",
    ".........KCKOOOOCYYYOOOOOK......",
    ".........KKOOOOOOCYYOOOOOYKKK...",
    ".........KOOOOOOCCOOOOOOOYYYYKKK",
    "........KKOOYYCCKCOOOOOOOOYYYYYK",
    ".........WKYYYYCKCOOOOOOOOOOOOOK",
    "..........KYYYYYKOOOOOOOKKKKKKKK",
    "........KKYYYYYYKOOOOOOK........",
    ".......KYWYWYYYWKWOWOOOOK.......",
    "........KKKKKKKKKKKKKKKK........"
  },
  { /* stage 2 : young dino, red crest */
    ".........KKK.KKK.KKK............",
    "........RKRKRKRKRKRK............",
    "........KYYRKYYRKYKKK...........",
    "......KKKKYYYYYYYK..............",
    "......KWEYYYYYYYYYK.............",
    ".....KYEEYYYYYYYYYYK............",
    "...KKYYEKYYYYYYYYYYYK...........",
    "..KYYYYYYYYYYYYYYYYYK...........",
    ".KYKYYYYYYYYYYYYYYYYK...........",
    ".KYYYYYYYYYYYYYYYYYYOKK.........",
    ".KKKKKKKKKKKKYYYYYRYOOOK........",
    ".KCCWCCWCCWCCYYYYYRRROOK.K......",
    "..KCCCCCCCCCCYYYYYYYROOOKOK.K...",
    "...KKKKKYYYYCKCYYYYYRRROOOK.KK..",
    "........KYYCKOOCYYYYOOROOOKKYK..",
    "........KYCKOOOOCYYYOORRRK.KYKK.",
    "........KCKOOOOOOCYYOOOORYKYK...",
    "........KKOOOOOOCCOOOOOOOYYYYKKK",
    "........KKOOYYCCKCOOOOOOOOYYYYYK",
    ".........WKYYYYCKCOOOOOOOOOOOOOK",
    "..........KYYYYYKOOOOOOOKKKKKKKK",
    "........KKYYYYYYKOOOOOOK........",
    ".......KYWYWYYYWKWOWOOOOK.......",
    "........KKKKKKKKKKKKKKKK........"
  },
  { /* stage 3 : grand dino, horn and back plates */
    "..........KKKK....KKKK..........",
    ".........KYRRK.CKKCCK...........",
    "..........KYRYKKCCCK............",
    "......KKKKYYYYYYYCYK............",
    "......KWEYYYYYYYYYYK............",
    ".....KYEEYYYYYYYYYYYKK..........",
    "...KKYYEKYYYYYYYYYYYRRK.........",
    "..KYYYYYYYYYYYYYYYYRRRRK........",
    ".KYKYYYYYYYYYYYYYYYYYYRRK.......",
    ".KYYYYYYYYYYYYYYYYYYORRRRK......",
    ".KKKKKKKKKKKKYYYYYYYOOOYRRK.....",
    ".KCWWCWWCWWCCYYYYYYYOOORRRRK....",
    "..KWCCWCCWCCCYYYYYYYOOOOOOYYK...",
    "...KKKKYYWYYCKCYYYYYOOOOOOYYK...",
    ".......KYYYCKOOCYYYYOOOOOOYKKK..",
    ".......KYYCKOOOOCYYYOOOOOOK.....",
    ".......KYCKOOOOOOCYYOOOOOYYKK...",
    ".......KYKOOOOOOCCOOOOOOOYYYYKKK",
    "........KOOOYYCCKCOOOOOOOOYYYYYK",
    ".........KKYYYYCKCOOOOOOOOOOOOOK",
    "..........KYYYYYKOOOOOOOKKKKKKKK",
    "........KKYYYYYYKOOOOOOK........",
    ".......KYWYWYYYWKWOWOOOOK.......",
    "........KKKKKKKKKKKKKKKK........"
  }
};
static const char *PET_NAMES[4] = { "DINOEUF", "MINIDINO", "DINOSAUR", "MEGADINO" };
static const u8 PET_COLS[4] = { 11, 12, 13, 14 };

static u8 pet_pixel(char p, int sleep) {
    switch (p) {
    case 'K': return 15;
    case 'Y': return 12;
    case 'O': return 16;
    case 'C': return 17;
    case 'R': return 18;
    case 'E': return sleep ? 12 : 19;
    case 'W': return sleep ? 12 : COL_TEXT;
    default:  return COL_BG;
    }
}
static void draw_pet(int x, int y, int scale, int dance, int sleep) {
    int i, j;
    y += dance;
    if (dance) x += (frame_count >> 3) & 1 ? 1 : -1;  /* little dance sway */
    for (j = 0; j < 24; j++) {
        const char *row = PET_SPR[pet_stage][j];
        for (i = 0; i < 32; i++) {
            char p = row[i];
            if (p == '.') continue;
            rect(x + i * scale, y + j * scale, scale, scale,
                 pet_pixel(p, sleep));
        }
    }
    if (sleep) text(x + 28 * scale, y + 2, "zZ", COL_DIM);
}
/* Miniature for the pattern header: sprite sampled every other pixel,
   16x12, bobs while playing, eyes closed while sleeping. */
static void draw_pet_mini(int x, int y) {
    int i, j;
    if (playing && (play_step & 1)) y -= 1;
    for (j = 0; j < 24; j += 2) {
        const char *row = PET_SPR[pet_stage][j];
        for (i = 0; i < 32; i += 2) {
            char p = row[i];
            if (p == '.') continue;
            rect(x + i / 2, y + j / 2, 1, 1, pet_pixel(p, pet_sleeping));
        }
    }
}

/* ---------- PSG sound ---------- */
#define SND_L  (*(vu16*)0x04000080)
#define SND_H  (*(vu16*)0x04000082)
#define SND_X  (*(vu16*)0x04000084)
#define CH1_SWEEP (*(vu16*)0x04000060)
#define CH1_ENV   (*(vu16*)0x04000062)
#define CH1_FREQ  (*(vu16*)0x04000064)
#define CH2_ENV   (*(vu16*)0x04000068)
#define CH2_FREQ  (*(vu16*)0x0400006C)
#define CH3_CNT   (*(vu16*)0x04000070)
#define CH3_VOL   (*(vu16*)0x04000072)
#define CH3_FREQ  (*(vu16*)0x04000074)
#define CH4_ENV   (*(vu16*)0x04000078)
#define CH4_FREQ  (*(vu16*)0x0400007C)
#define WAVE_RAM  ((vu8*)0x04000090)

static int cur_wave = -1;
static void load_wave(int preset) {
    int i;
    if (preset == cur_wave) return;
    cur_wave = preset;
    CH3_CNT = 0x0040;               /* DAC off, write bank 0 */
    for (i = 0; i < 32; i += 2) {
        int a, b;
        if (preset == 0) {          /* triangle */
            a = i < 16 ? i : 31 - i; b = (i + 1) < 16 ? i + 1 : 30 - i;
        } else if (preset == 1) {   /* saw */
            a = 15 - (i >> 1); b = 15 - ((i + 1) >> 1);
        } else if (preset == 2) {   /* soft square */
            a = i < 16 ? 13 : 2; b = (i + 1) < 16 ? 13 : 2;
        } else {                    /* bass pulse */
            a = i < 8 ? 15 : 0; b = (i + 1) < 8 ? 15 : 0;
        }
        WAVE_RAM[i >> 1] = (u8)((a << 4) | b);
    }
    CH3_CNT = 0x0080;               /* DAC on, play bank 0 */
}
static void sound_init(void) {
    SND_X = 0x0080;                 /* PSG on */
    SND_L = 0xFF77;                 /* all channels both sides, max master */
    SND_H = 0x0002;                 /* PSG volume 100% */
    CH1_SWEEP = 0;
    load_wave(0);
}
static void trigger(int ch, u8 note, u8 param) {
    if (note == NOTE_OFF) {
        if (ch == 0) { CH1_ENV = 0x0000; CH1_FREQ = 0x8000; }
        if (ch == 1) { CH2_ENV = 0x0000; CH2_FREQ = 0x8000; }
        if (ch == 2) { CH3_VOL = 0x0000; CH3_FREQ = 0x8000; }
        if (ch == 3) { CH4_ENV = 0x0000; CH4_FREQ = 0x8000; }
        return;
    }
    if (ch == 3) {
        /* drum presets: 1 kick 2 snare 3 hat 4 open hat ; param = accent 0..3 */
        static const u16 drum_env[4]  = { 0xF300, 0xD200, 0xA100, 0xA400 };
        static const u16 drum_freq[4] = { 0x0073, 0x0041, 0x0020, 0x0020 };
        int d = (note - 1) & 3;
        u16 env = drum_env[d];
        int vol = ((env >> 12) & 15) - (3 - (param & 3)) * 2;
        if (vol < 1) vol = 1;
        CH4_ENV = (u16)((env & 0x0F00) | (vol << 12));
        CH4_FREQ = (u16)(0x8000 | drum_freq[d]);
        return;
    }
    if (note < 1 || note > 60) return;
    {
        u16 freq = NOTE_FREQ[note - 1];
        if (ch == 0) {
            CH1_SWEEP = 0;
            CH1_ENV = (u16)(0xC300 | ((param & 3) << 6));
            CH1_FREQ = (u16)(0x8000 | freq);
        } else if (ch == 1) {
            CH2_ENV = (u16)(0xB300 | ((param & 3) << 6));
            CH2_FREQ = (u16)(0x8000 | freq);
        } else {
            load_wave(param & 3);
            CH3_VOL = 0x2000;       /* 100% */
            CH3_FREQ = (u16)(0x8000 | freq);
        }
    }
}
static void all_notes_off(void) {
    int ch; for (ch = 0; ch < 4; ch++) trigger(ch, NOTE_OFF, 0);
}

/* ---------- song data ---------- */
#define N(midi) ((u8)((midi) - 35))
static void default_song(void) {
    int p, s, c;
    for (p = 0; p < NPAT; p++)
        for (s = 0; s < NSTEPS; s++)
            for (c = 0; c < NCH; c++) { patterns[p][s][c][0] = 0; patterns[p][s][c][1] = 2; }
    for (s = 0; s < 16; s++) sequence[s] = 0;
    sequence[0] = 0; sequence[1] = 1; seq_len = 2; song_mode = 1; bpm = 132;
    /* pattern 0 : A minor groove */
    {
        static const u8 lead[16] = {0,0,72,0,76,0,74,72, 0,0,69,0,72,0,0,0};
        static const u8 arp[16]  = {57,60,64,60,57,60,64,60, 53,57,60,57,55,59,62,59};
        static const u8 bass[16] = {45,0,0,45,0,0,45,0, 41,0,0,41,0,43,0,0};
        static const u8 drum[16] = {1,0,3,0,2,0,3,0, 1,0,3,0,2,0,3,4};
        for (s = 0; s < 16; s++) {
            if (lead[s]) { patterns[0][s][0][0] = N(lead[s]); patterns[0][s][0][1] = 2; }
            patterns[0][s][1][0] = N(arp[s]);  patterns[0][s][1][1] = 1;
            if (bass[s]) { patterns[0][s][2][0] = N(bass[s]); patterns[0][s][2][1] = 0; }
            if (drum[s]) { patterns[0][s][3][0] = drum[s]; patterns[0][s][3][1] = 3; }
        }
    }
    /* pattern 1 : variation */
    {
        static const u8 lead[16] = {76,0,74,72,74,0,69,0, 0,72,0,74,76,0,79,0};
        static const u8 arp[16]  = {57,60,64,67,64,60,57,60, 53,57,60,65,60,57,55,59};
        static const u8 bass[16] = {45,0,45,0,0,45,0,0, 41,0,41,0,43,0,43,0};
        static const u8 drum[16] = {1,0,3,3,2,0,3,0, 1,0,3,0,2,2,3,4};
        for (s = 0; s < 16; s++) {
            if (lead[s]) { patterns[1][s][0][0] = N(lead[s]); patterns[1][s][0][1] = 2; }
            patterns[1][s][1][0] = N(arp[s]);  patterns[1][s][1][1] = 1;
            if (bass[s]) { patterns[1][s][2][0] = N(bass[s]); patterns[1][s][2][1] = 0; }
            if (drum[s]) { patterns[1][s][3][0] = drum[s]; patterns[1][s][3][1] = 3; }
        }
    }
}

/* ---------- SRAM save ---------- */
/* layout: magic(8) ver bpm seq_len song_mode pet[4] xp(4) seq(16)
           patterns(2048) checksum(2) */
#define SAVE_PAT_OFF 36
#define SAVE_SIZE (SAVE_PAT_OFF + NPAT * NSTEPS * NCH * 2 + 2)
static void save_song(void) {
    static const char magic[8] = { 'H','T','G','B','A','0','0','1' };
    int i, p, s, c, sum = 0;
    for (i = 0; i < 8; i++) SRAM[i] = (u8)magic[i];
    SRAM[8] = 1; SRAM[9] = bpm; SRAM[10] = seq_len; SRAM[11] = song_mode;
    SRAM[12] = pet_hunger; SRAM[13] = pet_happy; SRAM[14] = pet_energy; SRAM[15] = pet_stage;
    SRAM[16] = (u8)pet_xp; SRAM[17] = (u8)(pet_xp >> 8);
    SRAM[18] = (u8)(pet_xp >> 16); SRAM[19] = (u8)(pet_xp >> 24);
    for (i = 0; i < 16; i++) SRAM[20 + i] = sequence[i];
    i = SAVE_PAT_OFF;
    for (p = 0; p < NPAT; p++)
        for (s = 0; s < NSTEPS; s++)
            for (c = 0; c < NCH; c++) {
                SRAM[i++] = patterns[p][s][c][0];
                SRAM[i++] = patterns[p][s][c][1];
            }
    for (i = 0; i < SAVE_SIZE - 2; i++) sum += SRAM[i];
    SRAM[SAVE_SIZE - 2] = (u8)sum;
    SRAM[SAVE_SIZE - 1] = (u8)(sum >> 8);
    save_dirty = 0;
}
static int load_song(void) {
    static const char magic[8] = { 'H','T','G','B','A','0','0','1' };
    int i, p, s, c, sum = 0;
    for (i = 0; i < 8; i++) if (SRAM[i] != (u8)magic[i]) return 0;
    if (SRAM[8] != 1) return 0;
    for (i = 0; i < SAVE_SIZE - 2; i++) sum += SRAM[i];
    if ((u8)sum != SRAM[SAVE_SIZE - 2] || (u8)(sum >> 8) != SRAM[SAVE_SIZE - 1]) return 0;
    bpm = SRAM[9]; if (bpm < 60 || bpm > 240) bpm = 132;
    seq_len = SRAM[10]; if (seq_len < 1 || seq_len > 16) seq_len = 1;
    song_mode = SRAM[11] ? 1 : 0;
    pet_hunger = SRAM[12] > 100 ? 70 : SRAM[12];
    pet_happy  = SRAM[13] > 100 ? 70 : SRAM[13];
    pet_energy = SRAM[14] > 100 ? 80 : SRAM[14];
    pet_stage  = SRAM[15] > 3 ? 0 : SRAM[15];
    pet_xp = SRAM[16] | (SRAM[17] << 8) | ((u32)SRAM[18] << 16) | ((u32)SRAM[19] << 24);
    for (i = 0; i < 16; i++) sequence[i] = SRAM[20 + i] & 15;
    i = SAVE_PAT_OFF;
    for (p = 0; p < NPAT; p++)
        for (s = 0; s < NSTEPS; s++)
            for (c = 0; c < NCH; c++) {
                u8 n = SRAM[i++], prm = SRAM[i++];
                if (n != NOTE_OFF && n > 60) n = 0;
                patterns[p][s][c][0] = n;
                patterns[p][s][c][1] = prm & 15;
            }
    return 1;
}
static void mark_dirty(void) {
    save_dirty = 1;
    save_at = frame_count + 180;    /* autosave 3 s after last edit */
    last_activity = frame_count;
}

/* ---------- playback ---------- */
static u8 play_pat(void) { return song_mode ? sequence[play_seq % seq_len] : edit_pat; }
static void play_current_step(void) {
    int ch;
    u8 p = play_pat();
    for (ch = 0; ch < NCH; ch++) {
        u8 n = patterns[p][play_step][ch][0];
        if (n) trigger(ch, n, patterns[p][play_step][ch][1]);
    }
}
static void advance_step(void) {
    play_step++;
    if (play_step >= NSTEPS) {
        play_step = 0;
        if (song_mode) {
            play_seq++;
            if (play_seq >= seq_len) play_seq = 0;
            edit_pat = sequence[play_seq];
        }
    }
    play_current_step();
}
static void toggle_play(void) {
    playing = !playing;
    last_activity = frame_count;
    if (playing) {
        play_step = 0; step_acc = 0;
        if (song_mode) { play_seq = 0; edit_pat = sequence[0]; }
        play_current_step();
    } else {
        all_notes_off();
        if (save_dirty) save_song();
    }
}

/* ---------- pet logic ---------- */
static void pet_gain_xp(int pts) {
    static const u32 need[4] = { 0, 300, 1200, 3000 };
    pet_xp += pts;
    while (pet_stage < 3 && pet_xp >= need[pet_stage + 1]) {
        pet_stage++;
        pet_msg = 3; pet_msg_until = frame_count + 240;
        mark_dirty();
    }
}
static void mark_dirty_soft(void);
static void pet_tick_second(void) {
    static int sec;
    sec++;
    if (playing) {
        pet_gain_xp(2);
        if (pet_happy < 100 && (sec & 3) == 0) pet_happy++;
        if (pet_energy > 0 && sec % 20 == 0) pet_energy--;
    } else if (frame_count - last_activity < 60 * 30) {
        pet_gain_xp(1);             /* composing counts too */
    }
    if (sec % 45 == 0 && pet_hunger > 0) pet_hunger--;
    if (sec % 90 == 0 && pet_happy > 0 && !playing) pet_happy--;
    pet_sleeping = (!playing && frame_count - last_activity > 60 * 20);
    if (pet_sleeping && pet_energy < 100 && (sec & 1) == 0) pet_energy++;
    if ((sec % 30) == 0) mark_dirty_soft();
}
/* autosave pet state occasionally without touching activity timer */
static void mark_dirty_soft(void) {
    if (!save_dirty) { save_dirty = 1; save_at = frame_count + 60; }
}

/* ---------- screens ---------- */
static const char *NOTE_NAMES[12] = {
    "C-","C#","D-","D#","E-","F-","F#","G-","G#","A-","A#","B-"
};
static const char *DRUM_NAMES[4] = { "KICK", "SNR", "HAT", "OPEN" };
static const int CH_X[4] = { 20, 75, 130, 185 };

static void draw_header(const char *title) {
    rect(0, 0, 240, 16, COL_PANEL);
    rect(0, 15, 240, 1, COL_PANEL2);
    text(4, 2, title, COL_ACCENT);
    text(playing ? 173 : 191, 2, playing ? "LECTURE" : "ARRET",
         playing ? COL_ACCENT : COL_DIM);
}
static void draw_tracker(void) {
    int s, ch;
    static const char *names[4] = { "CARRE1", "CARRE2", "ONDE", "BRUIT" };
    /* 8 steps visible in the big font; window follows the play line
       while playing, the cursor while editing. */
    static int view_start;
    int focus = playing ? play_step : cur_row;
    if (focus < view_start) view_start = focus;
    if (focus >= view_start + 8) view_start = focus - 7;
    if (view_start > 8) view_start = 8;
    if (view_start < 0) view_start = 0;
    rect(0, 0, 240, 160, COL_BG);
    draw_header("PATTERN");
    text_dec2(70, 2, edit_pat + 1, COL_YELLOW);
    text_dec(94, 2, bpm, COL_TEXT);
    text(122, 2, "BPM", COL_DIM);
    draw_pet_mini(152, 2);
    /* channel headers */
    for (ch = 0; ch < 4; ch++) {
        text_sp(CH_X[ch], 18, names[ch], COL_PINK, 8);
        rect(CH_X[ch] - 3, 16, 1, 128, COL_PANEL2);
    }
    rect(0, 31, 240, 1, COL_PANEL2);
    for (s = view_start; s < view_start + 8; s++) {
        int y = 32 + (s - view_start) * 14;
        int is_play = playing && s == play_step && play_pat() == edit_pat;
        u8 bg = (s & 3) == 0 ? COL_BEAT : COL_BG;
        if (is_play) bg = COL_PLAY;
        rect(0, y, 240, 14, bg);
        if (is_play) rect(0, y, 3, 14, COL_ACCENT);
        text_dec2(0, y + 1, s + 1, (s & 3) == 0 ? COL_YELLOW : COL_DIM);
        for (ch = 0; ch < NCH; ch++) {
            u8 n = patterns[edit_pat][s][ch][0];
            u8 prm = patterns[edit_pat][s][ch][1];
            int x = CH_X[ch];
            if (n == 0) {
                text(x, y + 1, "---", COL_DIM);
            } else if (n == NOTE_OFF) {
                text(x, y + 1, "OFF", COL_PINK);
            } else if (ch == 3) {
                text(x, y + 1, DRUM_NAMES[(n - 1) & 3], COL_TEXT);
            } else {
                char t[4];
                const char *nm = NOTE_NAMES[(n - 1) % 12];
                t[0] = nm[0]; t[1] = nm[1]; t[2] = '0' + (2 + (n - 1) / 12); t[3] = 0;
                text(x, y + 1, t, COL_TEXT);
            }
            if (n) { char t[2]; t[0] = hexd(prm); t[1] = 0; text(x + 40, y + 1, t, COL_ACCENT); }
            else text(x + 40, y + 1, "-", COL_DIM);
        }
    }
    /* scrollbar: where the 8-step window sits in the 16 steps */
    rect(237, 32, 2, 112, COL_PANEL2);
    rect(237, 32 + view_start * 7, 2, 56, COL_DIM);
    /* cursor: thick orange frame, impossible to miss */
    if (cur_row >= view_start && cur_row < view_start + 8) {
        int cx = CH_X[cur_col >> 1] + ((cur_col & 1) ? 38 : -2);
        int cy = 32 + (cur_row - view_start) * 14;
        frame_thick(cx, cy, (cur_col & 1) ? 13 : 31, 14, COL_CURSOR);
    }
    text(4, 147, "SELECT:AIDE START:LECTURE", COL_DIM);
}
static void draw_song(void) {
    int i;
    rect(0, 0, 240, 160, COL_BG);
    draw_header("CHANSON");
    text(12, 22, "TEMPO", COL_TEXT);
    text_dec(130, 22, bpm, COL_YELLOW); text(166, 22, "BPM", COL_DIM);
    text(12, 40, "MODE", COL_TEXT);
    text(130, 40, song_mode ? "CHANSON" : "BOUCLE", COL_YELLOW);
    text(12, 58, "LONGUEUR", COL_TEXT);
    text_dec(130, 58, seq_len, COL_YELLOW); text(148, 58, "PATTERNS", COL_DIM);
    text(12, 80, "ORDRE DES PATTERNS :", COL_DIM);
    for (i = 0; i < 16; i++) {
        int x = 14 + (i & 7) * 28, y = 98 + (i >> 3) * 20;
        u8 c = i < seq_len ? COL_TEXT : COL_DIM;
        if (playing && song_mode && i == play_seq) rect(x - 3, y - 2, 24, 16, COL_PLAY);
        text_dec2(x, y, sequence[i] + 1, c);
        if (song_cur == 3 + i) frame_thick(x - 4, y - 3, 26, 18, COL_CURSOR);
    }
    if (song_cur < 3) frame_thick(8, 19 + song_cur * 18, 224, 17, COL_CURSOR);
    text(4, 147, loaded_save ? "SAUVEGARDE CHARGEE" : "NOUVEAU MORCEAU", COL_ACCENT);
}
static void gauge(int x, int y, const char *label, int v, u8 c) {
    text(x, y, label, COL_TEXT);
    rect(x + 70, y + 1, 100, 10, COL_PANEL2);
    rect(x + 70, y + 1, v, 10, c);
    frame_rect(x + 70, y + 1, 100, 10, COL_DIM);
    text_dec(x + 178, y, v, COL_TEXT);
}
static void draw_pet_screen(void) {
    int dance = playing ? ((play_step & 1) ? -3 : 0) : 0;
    rect(0, 0, 240, 160, COL_BG);
    draw_header("COMPAGNON");
    rect(56, 17, 128, 62, COL_PANEL);
    frame_rect(56, 17, 128, 62, COL_PANEL2);
    draw_pet(88, 22, 2, dance, pet_sleeping);
    text(20, 82, PET_NAMES[pet_stage], PET_COLS[pet_stage]);
    text(130, 82, "STADE", COL_DIM); text_dec(184, 82, pet_stage + 1, COL_TEXT);
    gauge(8, 95, "FAIM", pet_hunger, COL_YELLOW);
    gauge(8, 108, "HUMEUR", pet_happy, COL_PINK);
    gauge(8, 121, "ENERGIE", pet_energy, COL_ACCENT);
    text(8, 134, "XP", COL_DIM); text_dec(35, 134, (int)pet_xp, COL_TEXT);
    if (pet_msg && frame_count < pet_msg_until) {
        static const char *msgs[4] = { "", "MIAM !", "TROP BIEN !", "EVOLUTION !" };
        text(110, 134, msgs[pet_msg], COL_YELLOW);
    } else if (pet_sleeping) {
        text(110, 134, "IL DORT", COL_DIM);
    } else if (playing) {
        text(110, 134, "IL DANSE !", COL_ACCENT);
    }
    text(4, 146, "A:NOURRIR B:JOUER", COL_DIM);
}
static void draw_title(void) {
    rect(0, 0, 240, 160, COL_BG);
    text_big(57, 4, "HOUSTON", COL_ACCENT, 2);
    text_big(57, 28, "TRACKER", COL_TEXT, 2);
    text_big(93, 52, "GBA", COL_YELLOW, 2);
    draw_pet(88, 72, 2, (frame_count >> 4) & 1 ? -2 : 0, 0);
    text(30, 122, "TRACKER 4 CANAUX PSG", COL_TEXT);
    text(7, 135, "D'APRES HOUSTON TRACKER 2", COL_DIM);
    if ((frame_count >> 5) & 1) text(98, 148, "START", COL_YELLOW);
}
static void draw_help(void) {
    rect(0, 0, 240, 160, COL_PANEL);
    rect(0, 0, 240, 16, COL_BG);
    text(8, 2, "AIDE", COL_ACCENT);
    text(120, 2, "SELECT:FERMER", COL_DIM);
    text(8, 20, "CROIX : CURSEUR", COL_TEXT);
    text(8, 34, "A+HAUT/BAS : NOTE +-", COL_TEXT);
    text(8, 48, "A+GAUCHE/DROITE : OCTAVE", COL_TEXT);
    text(8, 62, "A : ECOUTER LA CASE", COL_TEXT);
    text(8, 76, "B : EFFACER LA CASE", COL_TEXT);
    text(8, 90, "A+B : NOTE OFF", COL_TEXT);
    text(8, 104, "B+L/R : PATTERN PREC/SUIV", COL_TEXT);
    text(8, 118, "L/R : ECRAN SUIVANT", COL_TEXT);
    text(8, 132, "START : LECTURE / ARRET", COL_TEXT);
    text(8, 146, "BRUIT : KICK SNR HAT OPEN", COL_YELLOW);
}

/* ---------- editing ---------- */
static void edit_cell(int dnote, int dparam) {
    int ch = cur_col >> 1;
    u8 *cell = patterns[edit_pat][cur_row][ch];
    if (cur_col & 1) {
        int v = cell[1] + dparam;
        if (v < 0) v = 0; if (v > 15) v = 15;
        cell[1] = (u8)v;
    } else {
        int n = cell[0];
        if (n == NOTE_OFF) n = 0;
        if (ch == 3) {
            n += (dnote > 0 ? 1 : -1);
            if (n < 1) n = 1; if (n > 4) n = 4;
        } else {
            if (n == 0) n = N(60);          /* start from C4 */
            else n += dnote;
            if (n < 1) n = 1; if (n > 60) n = 60;
        }
        cell[0] = (u8)n;
    }
    if (cell[0]) trigger(ch, cell[0], cell[1]);
    a_edited = 1;
    mark_dirty();
}

/* ---------- input ---------- */
static u16 keys, keys_prev, keys_hit;
static int repeat_timer;
static void poll_input(void) {
    keys_prev = keys;
    keys = (u16)(~REG_KEYINPUT) & 0x03FF;
    keys_hit = (u16)(keys & ~keys_prev);
    /* key repeat for directions */
    if (keys & KEY_DIRS) {
        if (keys_hit & KEY_DIRS) repeat_timer = 16;
        else if (--repeat_timer <= 0) {
            keys_hit |= (keys & KEY_DIRS);
            repeat_timer = 4;
        }
    }
    if (keys_hit) last_activity = frame_count;
}

/* VBlank IRQ + BIOS VBlankIntrWait (SWI 5): the CPU is halted (clock
   gated) between frames instead of spinning on REG_VCOUNT, which was
   the main battery drain. Standard BIOS contract: the handler acks
   REG_IF and ORs the IRQ flag into 0x03007FF8 for IntrWait, handler
   address at 0x03007FFC. PSG envelopes, DMA and SRAM are untouched;
   input/playback timing stays one poll per VBlank, as before. */
static void vblank_irq(void) {
    u16 irq = (u16)(REG_IE & REG_IF);
    REG_IF = irq;
    *(vu16*)0x03007FF8 |= irq;
}
static void irq_init(void) {
    REG_IME = 0;
    *(vu32*)0x03007FFC = (u32)vblank_irq;
    REG_DISPSTAT |= 0x0008;         /* VBlank IRQ enable */
    REG_IF = 0x0001;               /* ack any stale VBlank */
    REG_IE |= 0x0001;              /* enable VBlank IRQ */
    REG_IME = 1;
}
static void wait_vblank(void) {
    /* SWI 5 in ARM mode: number in bits 23-16 of the comment field. */
    __asm__ volatile("swi 0x050000" ::: "r0", "r1", "r2", "r3", "r12", "memory");
}

int main(void) {
    int i, page = 0, pending = 0, dirty = 1;
    REG_WAITCNT = 0x036F;           /* prudent ROM/SRAM waitstates (SuperCard) */
    irq_init();
    REG_DISPCNT = 0x0080;           /* forced blank while setting up */
    for (i = 0; i < 20; i++) PALRAM[i] = PALETTE[i];
    /* clear both mode 4 pages (fb is zero-filled BSS = COL_BG) */
    REG_DMA3SAD = (u32)fb; REG_DMA3DAD = (u32)VRAM;
    REG_DMA3CNT = (0x8400u << 16) | (240 * 160 / 4);
    REG_DMA3SAD = (u32)fb; REG_DMA3DAD = (u32)((u8*)VRAM + 0xA000);
    REG_DMA3CNT = (0x8400u << 16) | (240 * 160 / 4);
    wait_vblank();
    REG_DISPCNT = 0x0404;           /* mode 4, BG2, page 0 */
    default_song();
    loaded_save = load_song();
    sound_init();
    screen = 0;
    last_activity = 0;

    for (;;) {
        u16 hit;
        /* Flip to the page drawn last iteration, only during VBlank:
           the displayed page is never written to, so no tearing. */
        wait_vblank();
        if (pending) {
            page ^= 1;
            REG_DISPCNT = 0x0404 | (page ? 0x0010 : 0);
            pending = 0;
        }
        frame_count++;

        poll_input();
        hit = keys_hit;
        /* Redraw only when something visible changed (see draw below):
           any press/release (incl. key repeat via hit) counts. */
        if (hit || keys != keys_prev) dirty = 1;

        /* playback timing */
        if (playing) {
            u8 prev_step = play_step, prev_seq = play_seq, prev_pat = edit_pat;
            step_acc += bpm;
            while (step_acc >= 900) { step_acc -= 900; advance_step(); }
            if (play_step != prev_step || play_seq != prev_seq ||
                edit_pat != prev_pat)
                dirty = 1;          /* play line / dance / sequence moved */
        }
        if ((frame_count % 60) == 0) { pet_tick_second(); dirty = 1; }
        if (save_dirty && frame_count >= save_at) save_song();

        if (hit & KEY_A) a_edited = 0;
        if (hit & KEY_SELECT) help_on = !help_on;

        if (screen == 0) {
            if (hit & (KEY_START | KEY_A)) { screen = 1; help_on = 0; }
        } else if (!help_on) {
            if (hit & KEY_START) toggle_play();
            /* screen switch, unless B chord for pattern change */
            if ((hit & KEY_L) && !(keys & KEY_B)) { screen = screen == 1 ? 3 : screen - 1; if (save_dirty) save_song(); }
            if ((hit & KEY_R) && !(keys & KEY_B)) { screen = screen == 3 ? 1 : screen + 1; if (save_dirty) save_song(); }

            if (screen == 1) {
                /* B+L/R : change pattern */
                if ((hit & KEY_L) && (keys & KEY_B)) { b_chord = 1; edit_pat = (edit_pat + NPAT - 1) & 15; }
                if ((hit & KEY_R) && (keys & KEY_B)) { b_chord = 1; edit_pat = (edit_pat + 1) & 15; }
                if (keys & KEY_A) {
                    if (hit & KEY_UP)    edit_cell(1, 1);
                    if (hit & KEY_DOWN)  edit_cell(-1, -1);
                    if (hit & KEY_LEFT)  edit_cell(-12, -4);
                    if (hit & KEY_RIGHT) edit_cell(12, 4);
                    if (hit & KEY_B) {
                        int ch = cur_col >> 1;
                        patterns[edit_pat][cur_row][ch][0] = NOTE_OFF;
                        trigger(ch, NOTE_OFF, 0);
                        a_edited = 1;
                        mark_dirty();
                    }
                } else {
                    if (hit & KEY_UP)    cur_row = (cur_row + NSTEPS - 1) & 15;
                    if (hit & KEY_DOWN)  cur_row = (cur_row + 1) & 15;
                    if (hit & KEY_LEFT)  cur_col = (cur_col + 7) & 7;
                    if (hit & KEY_RIGHT) cur_col = (cur_col + 1) & 7;
                    if (hit & KEY_A) { /* unreachable, kept for clarity */ }
                    if (hit & KEY_B) b_chord = 0;
                    if ((keys_prev & KEY_B) && !(keys & KEY_B) && !b_chord) {
                        int ch = cur_col >> 1;
                        patterns[edit_pat][cur_row][ch][0] = 0;
                        mark_dirty();
                    }
                }
                /* A tap = preview (on release, if no edit happened) */
                if ((keys_prev & KEY_A) && !(keys & KEY_A) && !a_edited) {
                    int ch = cur_col >> 1;
                    u8 n = patterns[edit_pat][cur_row][ch][0];
                    if (n && n != NOTE_OFF) trigger(ch, n, patterns[edit_pat][cur_row][ch][1]);
                }
            } else if (screen == 2) {
                if (keys & KEY_A) {
                    int d = (hit & KEY_UP) ? 1 : (hit & KEY_DOWN) ? -1 : 0;
                    int big = (hit & KEY_RIGHT) ? 10 : (hit & KEY_LEFT) ? -10 : 0;
                    if (d || big) {
                        if (song_cur == 0) {
                            int v = bpm + d + big;
                            if (v < 60) v = 60; if (v > 240) v = 240;
                            bpm = (u8)v;
                        } else if (song_cur == 1) {
                            song_mode = !song_mode;
                        } else if (song_cur == 2) {
                            int v = seq_len + d;
                            if (v < 1) v = 1; if (v > 16) v = 16;
                            seq_len = (u8)v;
                        } else {
                            int i = song_cur - 3;
                            sequence[i] = (sequence[i] + (d > 0 ? 1 : 15)) & 15;
                        }
                        a_edited = 1;
                        mark_dirty();
                    }
                } else {
                    if (hit & KEY_UP)    song_cur = song_cur >= 11 ? song_cur - 8 : (song_cur >= 3 ? song_cur - 3 : 0);
                    if (hit & KEY_DOWN)  song_cur = song_cur < 3 ? 3 + song_cur : (song_cur < 11 ? song_cur + 8 : song_cur);
                    if (hit & KEY_LEFT)  song_cur = song_cur > 0 ? song_cur - 1 : 18;
                    if (hit & KEY_RIGHT) song_cur = song_cur < 18 ? song_cur + 1 : 0;
                    if ((keys_prev & KEY_A) && !(keys & KEY_A) && !a_edited && song_cur >= 3) {
                        edit_pat = sequence[song_cur - 3];
                        screen = 1;
                    }
                }
            } else if (screen == 3) {
                if (hit & KEY_A) {
                    pet_hunger = pet_hunger > 75 ? 100 : pet_hunger + 25;
                    pet_happy = pet_happy > 95 ? 100 : pet_happy + 5;
                    pet_msg = 1; pet_msg_until = frame_count + 180;
                    mark_dirty();
                }
                if (hit & KEY_B) {
                    pet_happy = pet_happy > 85 ? 100 : pet_happy + 15;
                    pet_energy = pet_energy < 8 ? 0 : pet_energy - 8;
                    pet_gain_xp(5);
                    pet_msg = 2; pet_msg_until = frame_count + 180;
                    mark_dirty();
                }
            }
        }

        /* Frame-driven animations that are not input/step/second driven:
           title dance+START blink (16-frame phase), pet dance sway
           (8-frame phase, odd steps), pet message expiry. */
        if (screen == 0 && (frame_count & 15) == 0) dirty = 1;
        if (screen == 3 && playing && (play_step & 1) &&
            (frame_count & 7) == 0) dirty = 1;
        if (pet_msg && frame_count == pet_msg_until) dirty = 1;

        /* Draw + DMA only on change: a static screen previously cost a
           full 240x160 redraw and a 38.4 KiB DMA every frame (60/s);
           now idle/editing frames just poll keys and halt. While
           playing, redraws drop to one per step. The displayed page is
           never written, flip still only during VBlank: no tearing. */
        if (dirty) {
            if (help_on && screen != 0) draw_help();
            else if (screen == 0) draw_title();
            else if (screen == 1) draw_tracker();
            else if (screen == 2) draw_song();
            else draw_pet_screen();

            /* Copy the RAM framebuffer to the hidden page (any time: it
               is not displayed), then flip at the next VBlank above. */
            REG_DMA3SAD = (u32)fb;
            REG_DMA3DAD = (u32)((u8*)VRAM + (page ? 0 : 0xA000));
            REG_DMA3CNT = (0x8400u << 16) | (240 * 160 / 4);
            pending = 1;
            dirty = 0;
        }
    }
    return 0;
}
