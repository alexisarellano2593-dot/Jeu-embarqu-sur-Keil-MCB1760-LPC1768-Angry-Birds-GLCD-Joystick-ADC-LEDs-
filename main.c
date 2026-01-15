#include <stdint.h>

#include "LPC17xx.h"
#include "RTE_Components.h"
#include "Board_GLCD.h"      /* GLCD (Graphic LCD) */
#include "GLCD_Config.h"
#include "GLCD_Fonts.h"
#include "Board_Buttons.h"   /* INT0 (Interrupción Externa 0) */
#include "Board_Joystick.h"
#include "Board_LED.h"       /* LED (Diodo Emisor de Luz) */
#include "RTE_Device.h"

/* ==========================
 *      Helpers
 * ========================== */

static void Delay_ms(unsigned int ms) {
  volatile unsigned int i, j;
  for (i = 0; i < ms; i++) {
    for (j = 0; j < 10000; j++) {
      __NOP();
    }
  }
}

static int clampi(int v, int lo, int hi) {
  if (v < lo) return lo;
  if (v > hi) return hi;
  return v;
}

/* int -> string decimal (sin stdio) */
static void utoa_dec(unsigned v, char *buf) {
  char tmp[12];
  int i = 0, j = 0;
  if (v == 0) { buf[0] = '0'; buf[1] = 0; return; }
  while (v > 0) { tmp[i++] = (char)('0' + (v % 10)); v /= 10; }
  while (i > 0) { buf[j++] = tmp[--i]; }
  buf[j] = 0;
}

static void utoa_dec_pad(unsigned v, char *buf, unsigned width) {
  char s[12];
  unsigned len = 0, i;
  utoa_dec(v, s);
  while (s[len]) len++;
  if (len >= width) {
    for (i = 0; i <= len; i++) buf[i] = s[i];
    return;
  }
  unsigned pad = width - len;
  for (i = 0; i < pad; i++) buf[i] = '0';
  for (i = 0; i <= len; i++) buf[pad + i] = s[i];
}

/* Espera robusta: suelta -> pulsa -> suelta (CENTER o INT0) */
static void WaitCenterOrButtonPress(void) {
  while ((Joystick_GetState() & JOYSTICK_CENTER) || Buttons_GetState()) {
    Delay_ms(20);
  }
  while (1) {
    if ((Joystick_GetState() & JOYSTICK_CENTER) || Buttons_GetState()) {
      Delay_ms(30);
      while ((Joystick_GetState() & JOYSTICK_CENTER) || Buttons_GetState()) {
        Delay_ms(20);
      }
      return;
    }
    Delay_ms(20);
  }
}

/* ==========================
 *      ADC (Convertidor Analógico a Digital)
 * ========================== */

static void ADC_Init(void) {
  LPC_SC->PCONP    |=  (1U << 12);
  LPC_SC->PCLKSEL0 &= ~(3U << 24);

  /* P0.25 -> AD0.2 */
  LPC_PINCON->PINSEL1 &= ~(3U << 18);
  LPC_PINCON->PINSEL1 |=  (1U << 18);

  /* SEL ch2 + CLKDIV + PDN */
  LPC_ADC->ADCR = (1U << 2) |
                  (1U << 8) |
                  (1U << 21);
}

static uint16_t ADC_Read(void) {
  LPC_ADC->ADCR &= ~(7U << 24);
  LPC_ADC->ADCR |=  (1U << 24);
  while (!(LPC_ADC->ADGDR & (1U << 31)));
  return (uint16_t)((LPC_ADC->ADGDR >> 4) & 0x0FFF);
}

/* ==========================
 *      LCD (Pantalla de Cristal Líquido)
 * ========================== */
#define LCD_WIDTH   320
#define LCD_HEIGHT  240

/* ==========================
 *      Estados
 * ========================== */
typedef enum {
  STATE_MENU   = 0,
  STATE_AIM    = 1,
  STATE_FLIGHT = 2,
  STATE_RESULT = 3
} GameState;

static GameState game_state;

/* ==========================
 *      Menú
 * ========================== */
#define TITLE_TEXT      "ANGRY BIRDS"
#define TITLE_LEN       11
#define TITLE_CHAR_W    16
#define TITLE_X         ((LCD_WIDTH - (TITLE_LEN * TITLE_CHAR_W)) / 2)
#define TITLE_Y         8

typedef struct { int x; int y; int speed; } Bird;
#define NUM_BIRDS 3
static Bird birds[NUM_BIRDS];

static int menuSelection = 0;
static uint32_t prevJoyMenu = 0;
static uint32_t prevBtnMenu = 0;

static uint32_t titleColors[] = {
  GLCD_COLOR_RED, GLCD_COLOR_BLUE, GLCD_COLOR_GREEN, GLCD_COLOR_YELLOW
};
#define NUM_TITLE_COLORS (sizeof(titleColors)/sizeof(titleColors[0]))
static int titleColorIndex   = 0;
static int titleColorCounter = 0;

static void ClearBird(int x, int y) {
  GLCD_SetForegroundColor(GLCD_COLOR_WHITE);
  GLCD_DrawRectangle(x, y, 12, 6);
  GLCD_DrawRectangle(x + 4, y - 3, 6, 3);
  GLCD_DrawRectangle(x + 12, y + 2, 3, 2);
}

static void DrawBird(int x, int y) {
  GLCD_SetForegroundColor(GLCD_COLOR_BLACK);
  GLCD_DrawRectangle(x, y, 12, 6);
  GLCD_SetForegroundColor(GLCD_COLOR_BLUE);
  GLCD_DrawRectangle(x + 4, y - 3, 6, 3);
  GLCD_SetForegroundColor(GLCD_COLOR_RED);
  GLCD_DrawRectangle(x + 12, y + 2, 3, 2);
}

static void ClearTitleArea(void) {
  GLCD_SetForegroundColor(GLCD_COLOR_WHITE);
  GLCD_DrawRectangle(10, 4, 300, 38);
}

static void ClearMenuArea(void) {
  GLCD_SetForegroundColor(GLCD_COLOR_WHITE);
  GLCD_DrawRectangle(40, 70, 240, 80);
}

static void Menu_Init(void) {
  GLCD_SetBackgroundColor(GLCD_COLOR_WHITE);
  GLCD_ClearScreen();

  menuSelection      = 0;
  titleColorIndex    = 0;
  titleColorCounter  = 0;

  prevJoyMenu        = Joystick_GetState();
  prevBtnMenu        = Buttons_GetState();

  birds[0].x = 0;    birds[0].y = 40;  birds[0].speed = 2;
  birds[1].x = -80;  birds[1].y = 80;  birds[1].speed = 3;
  birds[2].x = -40;  birds[2].y = 120; birds[2].speed = 1;

  GLCD_SetFont(&GLCD_Font_6x8);
  GLCD_SetForegroundColor(GLCD_COLOR_BLACK);
  GLCD_DrawString(40, 210, "Use joystick to navigate");
  GLCD_DrawString(40, 220, "Press INT0 or CENTER to select");
}

static void Menu_DrawDynamic(void) {
  int i;

  ClearTitleArea();
  GLCD_SetFont(&GLCD_Font_16x24);

  GLCD_SetForegroundColor(GLCD_COLOR_BLACK);
  GLCD_DrawString(TITLE_X - 1, TITLE_Y,     TITLE_TEXT);
  GLCD_DrawString(TITLE_X + 1, TITLE_Y,     TITLE_TEXT);
  GLCD_DrawString(TITLE_X,     TITLE_Y - 1, TITLE_TEXT);
  GLCD_DrawString(TITLE_X,     TITLE_Y + 1, TITLE_TEXT);

  GLCD_SetForegroundColor(titleColors[titleColorIndex]);
  GLCD_DrawString(TITLE_X, TITLE_Y, TITLE_TEXT);

  for (i = 0; i < NUM_BIRDS; i++) DrawBird(birds[i].x, birds[i].y);

  ClearMenuArea();
  GLCD_SetFont(&GLCD_Font_6x8);
  GLCD_SetForegroundColor(GLCD_COLOR_BLACK);

  GLCD_DrawString(70,  80, (menuSelection == 0) ? ">" : " ");
  GLCD_DrawString(80,  80, "START GAME");

  GLCD_DrawString(70,  95, (menuSelection == 1) ? ">" : " ");
  GLCD_DrawString(80,  95, "INSTRUCTIONS");

  GLCD_DrawString(70, 110, (menuSelection == 2) ? ">" : " ");
  GLCD_DrawString(80, 110, "EXIT");
}

static int Menu_UpdateLogic(void) {
  int i;

  for (i = 0; i < NUM_BIRDS; i++) {
    ClearBird(birds[i].x, birds[i].y);
    birds[i].x += birds[i].speed;
    if (birds[i].x > LCD_WIDTH + 20) birds[i].x = -30;
  }

  titleColorCounter++;
  if (titleColorCounter > 10) {
    titleColorCounter = 0;
    titleColorIndex++;
    if (titleColorIndex >= (int)NUM_TITLE_COLORS) titleColorIndex = 0;
  }

  {
    uint32_t joy     = Joystick_GetState();
    uint32_t joyEdge = joy & ~prevJoyMenu;
    prevJoyMenu      = joy;

    if (joyEdge & JOYSTICK_UP) {
      menuSelection--;
      if (menuSelection < 0) menuSelection = 2;
    }
    if (joyEdge & JOYSTICK_DOWN) {
      menuSelection++;
      if (menuSelection > 2) menuSelection = 0;
    }

    {
      uint32_t btn     = Buttons_GetState();
      uint32_t btnEdge = btn & ~prevBtnMenu;
      prevBtnMenu      = btn;

      if (btnEdge || (joyEdge & JOYSTICK_CENTER)) {
        if (menuSelection == 0) return 1;
        if (menuSelection == 1) return 2;
        if (menuSelection == 2) return 3;
      }
    }
  }
  return 0;
}

/* ==========================
 *      Niveles
 * ========================== */
#define CANNON_BASE_X      40
#define CANNON_BASE_Y      200
#define CANNON_BARREL_LEN  35

typedef struct { int x, y, w, h; } Obstacle;

typedef struct {
  int target_x, target_y, target_w, target_h;
  int moving;
  int move_min_x;
  int move_max_x;
  int move_speed;
  int obs_count;
  Obstacle obs[2];
} LevelDef;

static const LevelDef levels[3] = {
  { 250, (CANNON_BASE_Y - 35), 30, 30, 0, 0, 0, 0, 0, {{0,0,0,0},{0,0,0,0}} },
  { 275, (CANNON_BASE_Y - 55), 14, 14, 0, 0, 0, 0, 2,
    { {170, (CANNON_BASE_Y - 70), 12, 70},
      {210, (CANNON_BASE_Y - 90), 12, 90} } },
  { 220, (CANNON_BASE_Y - 55), 18, 18, 1, 200, 290, 2, 1,
    { {190, (CANNON_BASE_Y - 80), 14, 80}, {0,0,0,0} } }
};

static int level_index = 0;
static int shots_left  = 3;

static int target_x_curr = 0;
static int target_dir    = 1;

static void Level_Load(int idx) {
  level_index   = idx;
  shots_left    = 3;
  target_x_curr = levels[level_index].target_x;
  target_dir    = 1;
}

/* ==========================
 *      Ángulo 2° + ADC crudo
 * ========================== */
typedef struct { int16_t sin1000; int16_t cos1000; } AngleEntry;

#define ANGLE_MIN_DEG   15
#define ANGLE_STEP_DEG  2
#define NUM_ANGLES      31

static const AngleEntry angleLUT[NUM_ANGLES] = {
  {  259,  966 },{  292,  956 },{  326,  946 },{  358,  934 },{  391,  921 },
  {  423,  906 },{  454,  891 },{  485,  875 },{  515,  857 },{  545,  839 },
  {  574,  819 },{  602,  799 },{  629,  777 },{  656,  755 },{  682,  732 },
  {  707,  707 },{  732,  682 },{  755,  656 },{  777,  629 },{  799,  602 },
  {  819,  574 },{  839,  545 },{  857,  515 },{  875,  485 },{  891,  454 },
  {  906,  423 },{  921,  391 },{  934,  358 },{  946,  326 },{  956,  292 },
  {  966,  259 }
};

static int angleIndex     = 15; /* 45° */
static int prevAngleIndex = 15;

static uint16_t adc_last = 2048;
static int power_pct = 50;

static uint32_t prevJoyAim = 0;
static uint32_t prevBtnAim = 0;

/* ==========================
 *      Animaciones cortas
 * ========================== */
static void AnimateExplosion(int cx, int cy) {
  int frame;
  cx = clampi(cx, 10, LCD_WIDTH  - 10);
  cy = clampi(cy, 10, LCD_HEIGHT - 10);

  for (frame = 0; frame < 6; frame++) {
    int r = 2 + frame * 3;
    uint32_t col = (frame & 1) ? GLCD_COLOR_RED : GLCD_COLOR_YELLOW;

    GLCD_SetForegroundColor(col);
    GLCD_DrawRectangle(cx - r, cy - 1, 2 * r, 2);
    GLCD_DrawRectangle(cx - 1, cy - r, 2, 2 * r);
    GLCD_DrawRectangle(cx - r,     cy - r,     3, 3);
    GLCD_DrawRectangle(cx + r - 3, cy - r,     3, 3);
    GLCD_DrawRectangle(cx - r,     cy + r - 3, 3, 3);
    GLCD_DrawRectangle(cx + r - 3, cy + r - 3, 3, 3);

    Delay_ms(35);

    GLCD_SetForegroundColor(GLCD_COLOR_WHITE);
    GLCD_DrawRectangle(cx - r, cy - 1, 2 * r, 2);
    GLCD_DrawRectangle(cx - 1, cy - r, 2, 2 * r);
    GLCD_DrawRectangle(cx - r,     cy - r,     3, 3);
    GLCD_DrawRectangle(cx + r - 3, cy - r,     3, 3);
    GLCD_DrawRectangle(cx - r,     cy + r - 3, 3, 3);
    GLCD_DrawRectangle(cx + r - 3, cy + r - 3, 3, 3);
  }
}

static void AnimateDust(int cx, int cy) {
  int frame;
  cx = clampi(cx, 10, LCD_WIDTH  - 10);
  cy = clampi(cy, 10, LCD_HEIGHT - 10);

  for (frame = 0; frame < 4; frame++) {
    int w = 10 + frame * 6;
    int h = 4  + frame * 2;

    GLCD_SetForegroundColor(GLCD_COLOR_YELLOW);
    GLCD_DrawRectangle(cx - w/2, cy - h/2, w, h);
    GLCD_DrawRectangle(cx - w/2 - 6, cy - 1, 4, 2);
    GLCD_DrawRectangle(cx + w/2 + 2, cy - 1, 4, 2);

    Delay_ms(40);

    GLCD_SetForegroundColor(GLCD_COLOR_WHITE);
    GLCD_DrawRectangle(cx - w/2, cy - h/2, w, h);
    GLCD_DrawRectangle(cx - w/2 - 6, cy - 1, 4, 2);
    GLCD_DrawRectangle(cx + w/2 + 2, cy - 1, 4, 2);
  }
}

/* ==========================
 *      Dibujo escena
 * ========================== */
static void Game_DrawObstacles(void) {
  int i;
  GLCD_SetForegroundColor(GLCD_COLOR_BLUE);
  for (i = 0; i < levels[level_index].obs_count; i++) {
    GLCD_DrawRectangle(levels[level_index].obs[i].x,
                       levels[level_index].obs[i].y,
                       levels[level_index].obs[i].w,
                       levels[level_index].obs[i].h);
  }
}

static void Game_DrawTarget(uint32_t color) {
  GLCD_SetForegroundColor(color);
  GLCD_DrawRectangle(target_x_curr,
                     levels[level_index].target_y,
                     levels[level_index].target_w,
                     levels[level_index].target_h);
}

static void Game_TargetUpdate(void) {
  if (!levels[level_index].moving) return;

  Game_DrawTarget(GLCD_COLOR_WHITE);

  target_x_curr += target_dir * levels[level_index].move_speed;
  if (target_x_curr <= levels[level_index].move_min_x) {
    target_x_curr = levels[level_index].move_min_x;
    target_dir = 1;
  } else if (target_x_curr >= levels[level_index].move_max_x) {
    target_x_curr = levels[level_index].move_max_x;
    target_dir = -1;
  }

  Game_DrawTarget(GLCD_COLOR_RED);
}

/* ==========================
 *      Cañón + HUD
 * ========================== */
static void Game_DrawCannonBarrel(int idx, uint32_t color) {
  int t;
  GLCD_SetForegroundColor(color);

  for (t = 0; t < CANNON_BARREL_LEN; t += 2) {
    int x = CANNON_BASE_X + (t * angleLUT[idx].cos1000) / 1000;
    int y = CANNON_BASE_Y - (t * angleLUT[idx].sin1000) / 1000;
    GLCD_DrawRectangle(x, y, 2, 2);
  }

  {
    int tipX = CANNON_BASE_X + (CANNON_BARREL_LEN * angleLUT[idx].cos1000) / 1000;
    int tipY = CANNON_BASE_Y - (CANNON_BARREL_LEN * angleLUT[idx].sin1000) / 1000;
    GLCD_DrawRectangle(tipX - 1, tipY - 1, 4, 4);
  }
}

/* ? Barra verde rápida (la “de antes”) */
#define BAR_X       5
#define BAR_Y       75
#define BAR_WMAX    100
#define BAR_H       8

static void DrawPowerBarGreen(int pct) {
  int barW = (pct * BAR_WMAX) / 100;
  int i;

  /* 1) limpiar interior (6 líneas) */
  GLCD_SetForegroundColor(GLCD_COLOR_WHITE);
  for (i = 0; i < 6; i++) {
    GLCD_DrawRectangle(BAR_X + 1, BAR_Y + 1 + i, BAR_WMAX, 1);
  }

  /* 2) marco */
  GLCD_SetForegroundColor(GLCD_COLOR_BLACK);
  GLCD_DrawRectangle(BAR_X, BAR_Y, BAR_WMAX + 2, BAR_H);

  /* 3) relleno verde (6 líneas) */
  GLCD_SetForegroundColor(GLCD_COLOR_GREEN);
  for (i = 0; i < 6; i++) {
    if (barW > 0) GLCD_DrawRectangle(BAR_X + 1, BAR_Y + 1 + i, barW, 1);
  }
}

static void Game_DrawStaticHeader_AIM(void) {
  char n[8];
  GLCD_SetForegroundColor(GLCD_COLOR_WHITE);
  GLCD_DrawRectangle(0, 0, LCD_WIDTH, 32);

  GLCD_SetFont(&GLCD_Font_16x24);
  GLCD_SetForegroundColor(GLCD_COLOR_BLACK);
  GLCD_DrawString(120, 5, "AIM");

  GLCD_SetFont(&GLCD_Font_6x8);
  GLCD_DrawString(200, 10, "L");
  utoa_dec((unsigned)(level_index + 1), n);
  GLCD_DrawString(210, 10, n);
}

static void Game_DrawStaticHeader_FLIGHT(void) {
  char n[8];
  GLCD_SetForegroundColor(GLCD_COLOR_WHITE);
  GLCD_DrawRectangle(0, 0, LCD_WIDTH, 32);

  GLCD_SetFont(&GLCD_Font_16x24);
  GLCD_SetForegroundColor(GLCD_COLOR_BLACK);
  GLCD_DrawString(95, 5, "FLIGHT");

  GLCD_SetFont(&GLCD_Font_6x8);
  GLCD_DrawString(220, 10, "L");
  utoa_dec((unsigned)(level_index + 1), n);
  GLCD_DrawString(230, 10, n);
}

static void Game_DrawStaticScene_Common(void) {
  int i;

  GLCD_SetForegroundColor(GLCD_COLOR_GREEN);
  for (i = 0; i < 4; i++) {
    GLCD_DrawRectangle(0, CANNON_BASE_Y + 10 + i, LCD_WIDTH, 1);
  }

  GLCD_SetForegroundColor(GLCD_COLOR_BLACK);
  GLCD_DrawRectangle(CANNON_BASE_X - 6, CANNON_BASE_Y, 12, 10);

  Game_DrawObstacles();
  Game_DrawTarget(GLCD_COLOR_RED);
}

static void Game_UpdatePowerLEDs(void) {
  int ledsOn = (power_pct * 8) / 100;
  if (ledsOn < 0) ledsOn = 0;
  if (ledsOn > 8) ledsOn = 8;

  uint8_t mask;
  if (ledsOn == 0) mask = 0;
  else             mask = (uint8_t)((1U << ledsOn) - 1U);

  LED_SetOut(mask);
}

static void Game_AimDrawHUD(void) {
  char n[12];
  int angleDeg = ANGLE_MIN_DEG + angleIndex * ANGLE_STEP_DEG;

  /* limpiar solo zona texto HUD (pequeña) */
  GLCD_SetForegroundColor(GLCD_COLOR_WHITE);
  GLCD_DrawRectangle(0, 35, 260, 35);

  GLCD_SetFont(&GLCD_Font_6x8);
  GLCD_SetForegroundColor(GLCD_COLOR_BLACK);

  GLCD_DrawString(5, 35, "Level:");
  utoa_dec((unsigned)(level_index + 1), n);
  GLCD_DrawString(45, 35, n);

  GLCD_DrawString(70, 35, "Shots:");
  utoa_dec((unsigned)shots_left, n);
  GLCD_DrawString(105, 35, n);

  GLCD_DrawString(5, 45, "Angle:");
  utoa_dec((unsigned)angleDeg, n);
  GLCD_DrawString(45, 45, n);
  GLCD_DrawString(70, 45, "deg");

  GLCD_DrawString(5, 55, "ADC:");
  utoa_dec_pad((unsigned)adc_last, n, 4);
  GLCD_DrawString(30, 55, n);

  GLCD_DrawString(75, 55, "Pwr:");
  utoa_dec((unsigned)power_pct, n);
  GLCD_DrawString(100, 55, n);
  GLCD_DrawString(118, 55, "%");

  /* ? barra verde rápida */
  DrawPowerBarGreen(power_pct);
}

/* ==========================
 *      Colisión
 * ========================== */
static int PointInRect(int x, int y, int rx, int ry, int rw, int rh) {
  return (x >= rx) && (x < (rx + rw)) && (y >= ry) && (y < (ry + rh));
}

/* ==========================
 *      AIM
 * ========================== */
static void Game_AimInit(void) {
  angleIndex     = 15; /* 45° */
  prevAngleIndex = angleIndex;

  prevJoyAim = Joystick_GetState();
  prevBtnAim = Buttons_GetState();

  adc_last  = ADC_Read();
  power_pct = (int)((adc_last * 100U) / 4095U);

  GLCD_SetBackgroundColor(GLCD_COLOR_WHITE);
  GLCD_ClearScreen();

  Game_DrawStaticHeader_AIM();
  Game_DrawStaticScene_Common();

  Game_AimDrawHUD();
  Game_DrawCannonBarrel(angleIndex, GLCD_COLOR_BLACK);
  Game_UpdatePowerLEDs();
}

/* ==========================
 *      FLIGHT
 * ========================== */
#define FP_SCALE 1000
#define VMIN_FP  (3000)
#define VMAX_FP  (16000)

typedef struct {
  int32_t x_fp;
  int32_t y_fp;
  int32_t vx_fp;
  int32_t vy_fp;
  int     active;
  int16_t prev_x;
  int16_t prev_y;
} Projectile;

static Projectile proj;
static int last_shot_hit = 0;
static int impact_x = 0;
static int impact_y = 0;

static void DrawBall(int x, int y, uint32_t color) {
  GLCD_SetForegroundColor(color);
  GLCD_DrawRectangle(x - 2, y - 2, 5, 5);
}

static void RestoreStaticAt(int x, int y) {
  int i;

  if (PointInRect(x, y,
                  target_x_curr - 3, levels[level_index].target_y - 3,
                  levels[level_index].target_w + 6, levels[level_index].target_h + 6)) {
    Game_DrawTarget(GLCD_COLOR_RED);
  }

  for (i = 0; i < levels[level_index].obs_count; i++) {
    Obstacle o = levels[level_index].obs[i];
    if (PointInRect(x, y, o.x - 3, o.y - 3, o.w + 6, o.h + 6)) {
      GLCD_SetForegroundColor(GLCD_COLOR_BLUE);
      GLCD_DrawRectangle(o.x, o.y, o.w, o.h);
    }
  }

  if (PointInRect(x, y, (CANNON_BASE_X - 6) - 3, CANNON_BASE_Y - 3, 12 + 6, 10 + 6)) {
    GLCD_SetForegroundColor(GLCD_COLOR_BLACK);
    GLCD_DrawRectangle(CANNON_BASE_X - 6, CANNON_BASE_Y, 12, 10);
  }

  if (y >= (CANNON_BASE_Y + 7) && y <= (CANNON_BASE_Y + 18)) {
    GLCD_SetForegroundColor(GLCD_COLOR_GREEN);
    for (i = 0; i < 4; i++) {
      GLCD_DrawRectangle(0, CANNON_BASE_Y + 10 + i, LCD_WIDTH, 1);
    }
  }
}

static void Game_FlightInit(void) {
  int tipX, tipY;
  int32_t v_fp;

  GLCD_SetBackgroundColor(GLCD_COLOR_WHITE);
  GLCD_ClearScreen();

  Game_DrawStaticHeader_FLIGHT();
  Game_DrawStaticScene_Common();
  Game_DrawCannonBarrel(angleIndex, GLCD_COLOR_BLACK);

  tipX = CANNON_BASE_X + (CANNON_BARREL_LEN * angleLUT[angleIndex].cos1000) / 1000;
  tipY = CANNON_BASE_Y - (CANNON_BARREL_LEN * angleLUT[angleIndex].sin1000) / 1000;

  v_fp = VMIN_FP + ((int32_t)adc_last * (VMAX_FP - VMIN_FP)) / 4095;

  proj.x_fp = (int32_t)tipX * FP_SCALE;
  proj.y_fp = (int32_t)tipY * FP_SCALE;

  proj.vx_fp = (v_fp * (int32_t)angleLUT[angleIndex].cos1000) / 1000;
  proj.vy_fp = (v_fp * (int32_t)angleLUT[angleIndex].sin1000) / 1000;

  proj.active = 1;
  proj.prev_x = (int16_t)tipX;
  proj.prev_y = (int16_t)tipY;

  last_shot_hit = 0;
  impact_x = tipX;
  impact_y = tipY;

  DrawBall(tipX, tipY, GLCD_COLOR_BLACK);
}

static void Game_FlightUpdate(void) {
  int x, y;
  int stop = 0;
  const int32_t g_fp = 220;

  if (!proj.active) return;

  DrawBall(proj.prev_x, proj.prev_y, GLCD_COLOR_WHITE);
  RestoreStaticAt(proj.prev_x, proj.prev_y);

  Game_TargetUpdate();

  proj.x_fp += proj.vx_fp;
  proj.y_fp -= proj.vy_fp;
  proj.vy_fp -= g_fp;

  x = (int)(proj.x_fp / FP_SCALE);
  y = (int)(proj.y_fp / FP_SCALE);

  if (PointInRect(x, y, target_x_curr,
                  levels[level_index].target_y,
                  levels[level_index].target_w,
                  levels[level_index].target_h)) {
    last_shot_hit = 1;
    stop = 1;
  }

  if (!stop) {
    int i;
    for (i = 0; i < levels[level_index].obs_count; i++) {
      Obstacle o = levels[level_index].obs[i];
      if (PointInRect(x, y, o.x, o.y, o.w, o.h)) stop = 1;
    }
  }

  if (!stop && y >= (CANNON_BASE_Y + 10)) stop = 1;
  if (!stop && (x < 0 || x >= LCD_WIDTH || y < 0 || y >= LCD_HEIGHT)) stop = 1;

  DrawBall(x, y, GLCD_COLOR_BLACK);
  proj.prev_x = (int16_t)x;
  proj.prev_y = (int16_t)y;

  if (stop) {
    proj.active = 0;
    impact_x = x;
    impact_y = y;
  }
}

/* ==========================
 *      RESULT / END
 * ========================== */
static void Game_ResultInit(void) {
  char n[12];

  GLCD_SetBackgroundColor(GLCD_COLOR_WHITE);
  GLCD_ClearScreen();

  GLCD_SetFont(&GLCD_Font_16x24);
  GLCD_SetForegroundColor(GLCD_COLOR_BLACK);
  GLCD_DrawString(115, 70, last_shot_hit ? "HIT!" : "MISS");

  GLCD_SetFont(&GLCD_Font_6x8);
  GLCD_DrawString(80, 125, "Level:");
  utoa_dec((unsigned)(level_index + 1), n);
  GLCD_DrawString(115, 125, n);

  GLCD_DrawString(150, 125, "Shots left:");
  utoa_dec((unsigned)shots_left, n);
  GLCD_DrawString(215, 125, n);

  GLCD_DrawString(60, 155, "Press CENTER or INT0 to continue");
}

static void Game_ShowEndScreen(const char *msg1, const char *msg2) {
  GLCD_SetBackgroundColor(GLCD_COLOR_WHITE);
  GLCD_ClearScreen();

  GLCD_SetFont(&GLCD_Font_16x24);
  GLCD_SetForegroundColor(GLCD_COLOR_BLACK);
  GLCD_DrawString(70, 80, (char*)msg1);

  GLCD_SetFont(&GLCD_Font_6x8);
  GLCD_DrawString(70, 130, (char*)msg2);
  GLCD_DrawString(55, 160, "Press CENTER or INT0 to return");
}

/* ==========================
 *      MAIN
 * ========================== */
int main(void) {
  SystemInit();

  GLCD_Initialize();
  Joystick_Initialize();
  Buttons_Initialize();
  LED_Initialize();
  ADC_Init();

  game_state = STATE_MENU;
  Menu_Init();

  while (1) {
    switch (game_state) {

    case STATE_MENU: {
      int action = Menu_UpdateLogic();
      Menu_DrawDynamic();

      if (action == 1) {
        Level_Load(0);
        Game_AimInit();
        game_state = STATE_AIM;

      } else if (action == 2) {
        GLCD_SetBackgroundColor(GLCD_COLOR_WHITE);
        GLCD_ClearScreen();

        GLCD_SetFont(&GLCD_Font_16x24);
        GLCD_SetForegroundColor(GLCD_COLOR_BLACK);
        GLCD_DrawString(40, 60, "INSTRUCTIONS");

        GLCD_SetFont(&GLCD_Font_6x8);
        GLCD_DrawString(30, 100, "UP/DOWN: angle (2 deg step)");
        GLCD_DrawString(30, 112, "Potentiometer: power (ADC raw)");
        GLCD_DrawString(30, 124, "CENTER or INT0: shoot");
        GLCD_DrawString(30, 148, "3 shots per level");
        GLCD_DrawString(30, 172, "Press CENTER or INT0 to return");

        WaitCenterOrButtonPress();

        LED_SetOut(0x00);
        Menu_Init();
        Menu_DrawDynamic();
        prevJoyMenu = Joystick_GetState();
        prevBtnMenu = Buttons_GetState();
        game_state = STATE_MENU;

      } else if (action == 3) {
        GLCD_SetBackgroundColor(GLCD_COLOR_WHITE);
        GLCD_ClearScreen();
        GLCD_SetFont(&GLCD_Font_16x24);
        GLCD_SetForegroundColor(GLCD_COLOR_BLACK);
        GLCD_DrawString(60, 100, "GOODBYE :)");
        while (1) { }
      }

      Delay_ms(80);
      break;
    }

    case STATE_AIM: {
      uint32_t joy     = Joystick_GetState();
      uint32_t joyEdge = joy & ~prevJoyAim;
      prevJoyAim       = joy;

      uint32_t btn     = Buttons_GetState();
      uint32_t btnEdge = btn & ~prevBtnAim;
      prevBtnAim       = btn;

      Game_TargetUpdate();

      if (joyEdge & JOYSTICK_UP) {
        if (angleIndex < (NUM_ANGLES - 1)) angleIndex++;
      }
      if (joyEdge & JOYSTICK_DOWN) {
        if (angleIndex > 0) angleIndex--;
      }

      if (angleIndex != prevAngleIndex) {
        Game_DrawCannonBarrel(prevAngleIndex, GLCD_COLOR_WHITE);
        Game_DrawCannonBarrel(angleIndex, GLCD_COLOR_BLACK);
        prevAngleIndex = angleIndex;
      }

      adc_last  = ADC_Read();
      power_pct = (int)((adc_last * 100U) / 4095U);

      Game_AimDrawHUD();
      Game_UpdatePowerLEDs();

      if ((joyEdge & JOYSTICK_CENTER) || btnEdge) {
        game_state = STATE_FLIGHT;
        Game_FlightInit();
      }

      Delay_ms(35);
      break;
    }

    case STATE_FLIGHT:
      Game_FlightUpdate();
      if (!proj.active) {
        if (last_shot_hit) {
          AnimateExplosion(impact_x, impact_y);
        } else {
          AnimateDust(impact_x, impact_y);
          shots_left--;
        }
        game_state = STATE_RESULT;
        Game_ResultInit();
      }
      Delay_ms(25);
      break;

    case STATE_RESULT:
      WaitCenterOrButtonPress();

      if (last_shot_hit) {
        if (level_index >= 2) {
          Game_ShowEndScreen("YOU WIN!", "All 3 levels cleared.");
          WaitCenterOrButtonPress();
          LED_SetOut(0x00);
          Menu_Init();
          game_state = STATE_MENU;
        } else {
          Level_Load(level_index + 1);
          Game_AimInit();
          game_state = STATE_AIM;
        }
      } else {
        if (shots_left > 0) {
          Game_AimInit();
          game_state = STATE_AIM;
        } else {
          Game_ShowEndScreen("GAME OVER", "No shots left.");
          WaitCenterOrButtonPress();
          LED_SetOut(0x00);
          Menu_Init();
          game_state = STATE_MENU;
        }
      }
      break;

    default:
      game_state = STATE_MENU;
      Menu_Init();
      break;
    }
  }
}

