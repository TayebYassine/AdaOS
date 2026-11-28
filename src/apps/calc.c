#include "calc.h"

#include <stdint.h>

#include "clock.h"
#include "keyboard.h"
#include "libc.h"
#include "screen.h"

/* Screen layout, in the 0-based cells the screen driver uses. */
#define FRAME_TOP 2
#define FRAME_BOTTOM 21
#define FRAME_LEFT 27
#define FRAME_RIGHT 52

#define PANEL_TOP 3  // the display's own small box inside the frame
#define PANEL_BOTTOM 5
#define PANEL_LEFT 28
#define PANEL_RIGHT 51

#define DISPLAY_ROW 4  // the number being typed or the result
#define NOTE_ROW 6     // the operation waiting for its right side

#define BUTTON_TOP 7
#define BUTTON_LEFT 31
#define BUTTON_ROW_STEP 3
#define BUTTON_COL_STEP 6
#define BUTTON_COLS 4
#define BUTTON_ROWS 5
#define BUTTON_COUNT (BUTTON_COLS * BUTTON_ROWS)

#define HINT_ROW 23
#define HINT_LEFT 15

/* VGA colours. */
#define COLOR_FRAME 0x0F
#define COLOR_KEY 0x07
#define COLOR_VALUE 0x0A
#define COLOR_NOTE 0x08

/* Box drawing characters (CP437). */
#define BOX_HORIZ ((char)0xCD)
#define BOX_VERT ((char)0xBA)
#define BOX_TOPLEFT ((char)0xC9)
#define BOX_TOPRIGHT ((char)0xBB)
#define BOX_BOTLEFT ((char)0xC8)
#define BOX_BOTRIGHT ((char)0xBC)

/* Nine digits fit an int32 with room to grow; a tenth is dropped. */
#define DIGITS_MAX 99999999

/* The buttons, read left to right and top to bottom. */
static const char* const buttons[BUTTON_COUNT] = {
    "C", "A", "^", "/", "7", "8", "9", "*",  "4", "5",
    "6", "-", "1", "2", "3", "+", "0", "00", ".", "="};

static double acc;          // the left side of a waiting operation
static int32_t typed;       // the digits typed so far, without the point
static int typed_decimals;  // how many of them are after the point
static int has_dot;
static int entering;      // a number is being typed
static int pending;       // an operation waits for its right side
static int fresh_result;  // the display shows a finished result
static int failed;        // the last calculation could not be done
static char op;           // '+', '-', '*', '/' or '^' while pending

static int sel_r = 2;
static int sel_c = 1;

static uint16_t saved_cells[SCREEN_CELLS];
static int saved_row = 0;
static int saved_col = 0;

/* Copy src into dst, cutting it short rather than running past max. */
static void copy_text(char* dst, int max, const char* src) {
    int i = 0;

    if (max <= 0) {
        return;
    }

    while (src[i] != '\0' && i + 1 < max) {
        dst[i] = src[i];
        i++;
    }

    dst[i] = '\0';
}

/* Back to a fresh calculator: nothing typed, nothing waiting. */
static void clear_all(void) {
    acc = 0.0;
    typed = 0;
    typed_decimals = 0;
    has_dot = 0;
    entering = 0;
    pending = 0;
    fresh_result = 0;
    failed = 0;
    op = '\0';
}

/* The number the typed digits stand for. */
static double typed_value(void) {
    double scale = 1.0;

    if (typed_decimals == 0) {
        return (double)typed;
    }

    for (int i = 0; i < typed_decimals; i++) {
        scale *= 10.0;
    }

    return (double)typed / scale;
}

/* Start a new number, keeping the digits already typed as they are. */
static void begin_entry(void) {
    if (entering) {
        return;
    }

    typed = 0;
    typed_decimals = 0;
    has_dot = 0;
    entering = 1;
    fresh_result = 0;
}

/* Add one digit, or "count" of them for the 00 button. */
static void append_digit(int digit, int count) {
    begin_entry();

    for (int i = 0; i < count; i++) {
        if (typed > DIGITS_MAX) {
            break;
        }

        typed = typed * 10 + digit;

        if (has_dot) {
            typed_decimals++;
        }
    }
}

/* Take away the last thing typed: a digit, or the point itself. */
static void backspace(void) {
    if (!entering) {
        return;
    }

    if (typed_decimals > 0) {
        typed /= 10;
        typed_decimals--;
    } else if (has_dot) {
        has_dot = 0;
    } else {
        typed /= 10;
    }
}

/* Write a number as decimals with up to four decimal places and no trailing
 * zeros, the same text AdaScript's tostring gives: 690, 3.5, -0.125. A value
 * past a billion, whose digits a double no longer holds exactly, comes out as
 * "Inf" so the caller can report it as an error. */
static void value_text(double value, char* out, int max) {
    char whole[12];
    char frac[8];
    int32_t frac_digits = 0;
    int32_t whole_part;
    double rest;
    int places = 4;
    int negative = 0;
    int pos = 0;

    if (max <= 0) {
        return;
    }

    // A NaN never compares equal to itself.
    if (value != value) {
        copy_text(out, max, "NaN");
        return;
    }
    if (value >= 1000000000.0 || value <= -1000000000.0) {
        copy_text(out, max, "Inf");
        return;
    }

    if (value < 0.0) {
        negative = 1;
        value = -value;
    }

    whole_part = (int32_t)value;
    rest = value - (double)whole_part;

    // Four digits at most, then rounded on the fifth.
    for (int i = 0; i < places; i++) {
        int32_t digit;

        rest *= 10.0;
        digit = (int32_t)rest;
        if (digit > 9) {
            digit = 9;
        }
        frac_digits = frac_digits * 10 + digit;
        rest -= (double)digit;
    }
    if (rest >= 0.5) {
        frac_digits++;
        if (frac_digits >= 10000) {
            frac_digits -= 10000;
            whole_part++;
        }
    }
    while (places > 0 && frac_digits % 10 == 0) {
        frac_digits /= 10;
        places--;
    }

    itoa((int)whole_part, whole);

    if (negative && pos + 1 < max) {
        out[pos++] = '-';
    }
    for (int i = 0; whole[i] != '\0' && pos + 1 < max; i++) {
        out[pos++] = whole[i];
    }

    if (places > 0) {
        for (int i = places - 1; i >= 0; i--) {
            frac[i] = (char)('0' + frac_digits % 10);
            frac_digits /= 10;
        }

        if (pos + 1 < max) {
            out[pos++] = '.';
        }
        for (int i = 0; i < places && pos + 1 < max; i++) {
            out[pos++] = frac[i];
        }
    }

    out[pos] = '\0';
}

/* The text of the number being typed, with its point and trailing zeros. */
static void typed_text(char* out, int max) {
    char whole[12];
    int32_t high = typed;
    int32_t left = typed;
    int32_t place = 1;
    int pos;

    for (int i = 0; i < typed_decimals; i++) {
        high /= 10;
    }

    itoa((int)high, whole);
    copy_text(out, max, whole);
    pos = (int)strlen(out);

    if (!has_dot) {
        return;
    }

    if (pos + 1 < max) {
        out[pos++] = '.';
    }

    for (int i = 0; i < typed_decimals - 1; i++) {
        place *= 10;
    }
    for (int i = typed_decimals; i > 0; i--) {
        if (pos + 1 < max) {
            out[pos++] = (char)('0' + (left / place) % 10);
        }
        place /= 10;
    }

    out[pos] = '\0';
}

/* What the display shows now. A result too large for the display, or a stray
 * NaN, is an error rather than "Inf" or "NaN". */
static void display_text(char* out, int max) {
    if (failed) {
        copy_text(out, max, "Error");
        return;
    }

    if (entering) {
        typed_text(out, max);
    } else {
        value_text(acc, out, max);
    }

    if (strcmp(out, "Inf") == 0 || strcmp(out, "NaN") == 0) {
        failed = 1;
        copy_text(out, max, "Error");
    }
}

/* Press one button: a digit, the point, C, A, an operator or "=". */
static void press(const char* act) {
    double entry;

    // Every key but A starts a new sum after an error.
    if (failed && !(act[0] == 'A' && act[1] == '\0')) {
        clear_all();
    }

    if (act[0] == 'A' && act[1] == '\0') {
        clear_all();
        return;
    }
    if (act[0] == 'C' && act[1] == '\0') {
        backspace();
        return;
    }
    if (act[0] == '.' && act[1] == '\0') {
        begin_entry();
        has_dot = 1;
        return;
    }
    if (act[0] >= '0' && act[0] <= '9') {
        append_digit(act[0] - '0', (int)strlen(act));
        return;
    }

    entry = typed_value();

    if (pending) {
        // A second operator with nothing typed after it only replaces the
        // first; otherwise the waiting operation is finished now.
        if (entering) {
            if (op == '+') {
                acc = acc + entry;
            } else if (op == '-') {
                acc = acc - entry;
            } else if (op == '*') {
                acc = acc * entry;
            } else if (op == '/') {
                if (entry == 0.0) {
                    failed = 1;
                } else {
                    acc = acc / entry;
                }
            } else if (op == '^') {
                int32_t power = (int32_t)entry;

                // Only whole powers: 2^3 is a multiplication, 2^0.5 is not.
                if ((double)power != entry || power < 0) {
                    failed = 1;
                } else {
                    double base = acc;
                    double raised = 1.0;

                    for (int32_t i = 0; i < power; i++) {
                        raised = raised * base;
                    }
                    acc = raised;
                }
            }
        }
    } else if (!fresh_result) {
        // The number typed so far is the left side of the new operation; after
        // "=" the result already is.
        acc = entry;
    }

    if (failed) {
        // The display says Error and the next key starts again.
        return;
    }

    if (act[0] == '=') {
        op = '\0';
        pending = 0;
        entering = 0;
        has_dot = 0;
        typed_decimals = 0;
        typed = 0;
        fresh_result = 1;
    } else {
        op = act[0];
        pending = 1;
        entering = 0;
        fresh_result = 0;
    }
}

/* Draw the outer frame and the display's own box around it. */
static void draw_frame(void) {
    screen_put_at(FRAME_TOP, FRAME_LEFT, BOX_TOPLEFT, COLOR_FRAME);
    screen_put_at(FRAME_TOP, FRAME_RIGHT, BOX_TOPRIGHT, COLOR_FRAME);
    screen_put_at(FRAME_BOTTOM, FRAME_LEFT, BOX_BOTLEFT, COLOR_FRAME);
    screen_put_at(FRAME_BOTTOM, FRAME_RIGHT, BOX_BOTRIGHT, COLOR_FRAME);

    for (int c = FRAME_LEFT + 1; c < FRAME_RIGHT; c++) {
        screen_put_at(FRAME_TOP, c, BOX_HORIZ, COLOR_FRAME);
        screen_put_at(FRAME_BOTTOM, c, BOX_HORIZ, COLOR_FRAME);
    }
    for (int r = FRAME_TOP + 1; r < FRAME_BOTTOM; r++) {
        screen_put_at(r, FRAME_LEFT, BOX_VERT, COLOR_FRAME);
        screen_put_at(r, FRAME_RIGHT, BOX_VERT, COLOR_FRAME);
    }

    screen_put_at(PANEL_TOP, PANEL_LEFT, BOX_TOPLEFT, COLOR_FRAME);
    screen_put_at(PANEL_TOP, PANEL_RIGHT, BOX_TOPRIGHT, COLOR_FRAME);
    screen_put_at(PANEL_BOTTOM, PANEL_LEFT, BOX_BOTLEFT, COLOR_FRAME);
    screen_put_at(PANEL_BOTTOM, PANEL_RIGHT, BOX_BOTRIGHT, COLOR_FRAME);

    for (int c = PANEL_LEFT + 1; c < PANEL_RIGHT; c++) {
        screen_put_at(PANEL_TOP, c, BOX_HORIZ, COLOR_FRAME);
        screen_put_at(PANEL_BOTTOM, c, BOX_HORIZ, COLOR_FRAME);
    }
    for (int r = PANEL_TOP + 1; r < PANEL_BOTTOM; r++) {
        screen_put_at(r, PANEL_LEFT, BOX_VERT, COLOR_FRAME);
        screen_put_at(r, PANEL_RIGHT, BOX_VERT, COLOR_FRAME);
    }
}

/* Draw the twenty buttons, four columns and five rows. */
static void draw_buttons(void) {
    for (int i = 0; i < BUTTON_COUNT; i++) {
        int row = BUTTON_TOP + (i / BUTTON_COLS) * BUTTON_ROW_STEP;
        int col = BUTTON_LEFT + (i % BUTTON_COLS) * BUTTON_COL_STEP;

        screen_puts_at(row, col, buttons[i], COLOR_KEY);
    }
}

/* Redraw the display, the waiting operation and the cursor. */
static void render(void) {
    char text[24];
    int start;

    screen_fill_rect(DISPLAY_ROW, PANEL_LEFT + 1, DISPLAY_ROW, PANEL_RIGHT - 1,
                     ' ', COLOR_FRAME);
    screen_fill_rect(NOTE_ROW, PANEL_LEFT, NOTE_ROW, PANEL_RIGHT, ' ',
                     COLOR_FRAME);

    display_text(text, (int)sizeof(text));

    start = PANEL_RIGHT - 1 - (int)strlen(text);
    if (start < PANEL_LEFT + 2) {
        start = PANEL_LEFT + 2;
    }
    screen_puts_at(DISPLAY_ROW, start, text, COLOR_VALUE);

    if (pending && !failed) {
        char number[24];
        char note[32];
        int length;

        value_text(acc, number, (int)sizeof(number));

        length = (int)strlen(number);
        memcpy(note, number, (size_t)length);
        note[length] = ' ';
        note[length + 1] = op;
        note[length + 2] = '\0';

        start = PANEL_RIGHT - 1 - (length + 2);
        if (start < PANEL_LEFT + 2) {
            start = PANEL_LEFT + 2;
        }
        screen_puts_at(NOTE_ROW, start, note, COLOR_NOTE);
    }

    screen_move_to(BUTTON_TOP + sel_r * BUTTON_ROW_STEP,
                   BUTTON_LEFT + sel_c * BUTTON_COL_STEP);
}

/* The button a letter or symbol key stands for, or -1. */
static int button_for_key(int key) {
    char c;

    if (key < 0 || key > 0x7E) {
        return -1;
    }

    c = (char)key;
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }

    for (int i = 0; i < BUTTON_COUNT; i++) {
        if (buttons[i][0] == c && buttons[i][1] == '\0') {
            return i;
        }
    }

    return -1;
}

/* One keypress: the arrows move the selection, everything else presses. */
static void handle_key(int key) {
    int index;

    if (key == KEY_UP) {
        if (sel_r > 0) {
            sel_r--;
        }
        return;
    }
    if (key == KEY_DOWN) {
        if (sel_r < BUTTON_ROWS - 1) {
            sel_r++;
        }
        return;
    }
    if (key == KEY_LEFT) {
        if (sel_c > 0) {
            sel_c--;
        }
        return;
    }
    if (key == KEY_RIGHT) {
        if (sel_c < BUTTON_COLS - 1) {
            sel_c++;
        }
        return;
    }

    if (key == '\n' || key == ' ') {
        press(buttons[sel_r * BUTTON_COLS + sel_c]);
        return;
    }
    if (key == '\b') {
        press("C");
        return;
    }

    index = button_for_key(key);
    if (index >= 0) {
        sel_r = index / BUTTON_COLS;
        sel_c = index % BUTTON_COLS;
        press(buttons[index]);
    }
}

/* Run the calculator until Ctrl+E. */
void calc_run(void) {
    screen_save(saved_cells, &saved_row, &saved_col);
    clock_pause();

    screen_clear();
    draw_frame();
    draw_buttons();
    screen_puts_at(HINT_ROW, HINT_LEFT,
                   "Arrows move, Enter presses, Bksp deletes, ^E quits",
                   COLOR_NOTE);

    clear_all();
    sel_r = 2;
    sel_c = 1;
    render();

    for (;;) {
        int key = keyboard_getchar();

        if (key == KEY_CTRL_E) {
            break;
        }

        handle_key(key);
        render();
    }

    screen_restore(saved_cells, saved_row, saved_col);
    clock_resume();
}
