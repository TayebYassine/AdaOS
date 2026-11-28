#include "editor.h"

#include <stdint.h>

#include "clock.h"
#include "fs.h"
#include "keyboard.h"
#include "kmalloc.h"
#include "libc.h"
#include "screen.h"

#define TEXT_TOP 1                   // first row of the text
#define TEXT_ROWS (SCREEN_ROWS - 2)  // text rows, title and status excluded
#define TEXT_COLS SCREEN_COLS

#define LINES_INITIAL 64
#define LINE_MAX 255  // characters one line can hold
#define LINE_SIZE (LINE_MAX + 1)

#define COLOR_TEXT 0x0F      // everything else: operators and plain text
#define COLOR_BAR 0x70       // status and title bars: black on white
#define COLOR_KEYWORD 0x09   // light blue: structural AdaScript words
#define COLOR_COMMAND 0x05   // magenta: command names
#define COLOR_NUMBER 0x06    // orange: numbers outside strings
#define COLOR_STRING 0x02    // green: the text between double quotes
#define COLOR_TYPE 0x04      // red: data type names
#define COLOR_COMMENT 0x07   // light gray: from a "#" to the end of the line
#define COLOR_FUNCTION 0x0E  // yellow: built-in functions

/* Words AdaScript runs its own syntax with; none of them is a shell command. */
static const char* const highlight_keywords[] = {
    "and",       "break",     "cancel",       "continue",  "cursorconf",
    "do",        "done",      "elif",         "else",      "endfor",
    "endif",     "endon",     "endwhile",     "endl",      "exit",
    "false",     "fi",        "for",          "from",      "if",
    "in",        "not",       "null",         "on",        "or",
    "return",    "step",      "then",         "to",        "true",
    "typeof",    "while",     "range",        "color",     "black",
    "blue",      "green",     "cyan",         "red",       "magenta",
    "brown",     "lightgray", "darkgray",     "lightblue", "lightgreen",
    "lightcyan", "lightred",  "lightmagenta", "yellow",    "white",
    "function",  "endfunc",   "repeat",       "until",     "push",
    "pop"};

/* The functions the expression parser calls by name. */
static const char* const highlight_functions[] = {
    "lengthof", "sizeof",    "find",    "startswith",     "endswith",
    "includes", "toupper",   "tolower", "tostring",       "toint",
    "tobool",   "isnumeric", "isalpha", "isalphanumeric", "replace",
    "abs",      "min",       "max",     "sqrt",           "pow",
    "floor",    "ceil",      "round",   "substr",         "trim",
    "chr",      "ord"};

/* Shell built-ins and the AdaScript statement keywords. */
static const char* const highlight_commands[] = {
    "cal",       "calc",      "cat",     "cd",      "clear",    "clearscreen",
    "cp",        "define",    "delete",  "disk",    "find",     "help",
    "input",     "ls",        "mem",     "mkdir",   "mode",     "mv",
    "print",     "pwd",       "reboot",  "rm",      "run",      "setdate",
    "settime",   "shutdown",  "sleep",   "snake",   "tasks",    "tetris",
    "time",      "tree",      "uptime",  "ver",     "write",    "writecell",
    "erasecell", "keepalive", "setcursor"};

/* The names the AdaScript parser accepts after a "define" or a ":". */
static const char* const highlight_types[] = {
    "bool",   "float", "int",   "int8",   "int16",  "int32",
    "string", "uint",  "uint8", "uint16", "uint32",
};

static char* lines = 0;  // line_capacity * LINE_SIZE bytes from the heap
static uint32_t line_capacity = 0;  // lines the buffer can hold

static int highlighting = 0;       // only .as files are coloured
static uint8_t colors[LINE_SIZE];  // colour of each character of a line

static char path[FS_PATH_MAX];
static char title[FS_NAME_MAX];

// Set when part of the file on disk was dropped on the way in, because a line
// ran past LINE_MAX or the heap could not give the buffer another line.
// Writing the buffer back would then lose the rest of the file, so saving is
// refused while this is set.
static int truncated = 0;

static uint32_t line_count = 1;
static uint32_t cursor_line = 0;
static uint32_t cursor_col = 0;
static uint32_t first_line = 0;  // top line of the view
static uint32_t first_col = 0;   // leftmost column of the view

// Lines changed since the last repaint, and the view those changes were drawn
// at. Repainting the whole page on every keystroke was the editor's visible
// sluggishness; only the lines an edit touched need to go back up.
static uint32_t dirty_first = 0;
static uint32_t dirty_last = 0;
static int dirty_none = 1;
static uint32_t drawn_first_line = 0;
static uint32_t drawn_first_col = 0;
static int full_redraw = 1;

static char note[24] = "";  // short message for the status bar

static uint16_t saved_cells[SCREEN_CELLS];
static int saved_row = 0;
static int saved_col = 0;

/* Make room for "needed" lines, doubling the buffer each time it fills.
 * Returns 0 when the heap cannot give the room; whatever was loaded stays.
 * Every line pointer is invalidated, so take them again afterwards. */
static int grow_lines(uint32_t needed) {
    uint32_t capacity;
    char* grown;

    if (needed <= line_capacity) {
        return 1;
    }

    capacity = (line_capacity != 0) ? line_capacity : LINES_INITIAL;

    while (capacity < needed) {
        // The next doubling would wrap a 32-bit count; nothing that large is
        // addressable anyway.
        if (capacity > 0x3FFFFFFFu) {
            return 0;
        }

        capacity *= 2;
    }

    // kmalloc() takes a byte count, so a capacity whose product would wrap is
    // no capacity at all.
    if (capacity > 0x7FFF0000u / LINE_SIZE) {
        return 0;
    }

    grown = (char*)kmalloc((size_t)capacity * LINE_SIZE);

    if (grown == 0) {
        return 0;
    }

    if (lines != 0) {
        memcpy(grown, lines, (size_t)line_count * LINE_SIZE);
    }

    kfree(lines);

    lines = grown;
    line_capacity = capacity;

    return 1;
}

/* The buffer of one line. */
static char* line_at(uint32_t index) { return lines + index * LINE_SIZE; }

/* Characters in one line. */
static uint32_t line_length(uint32_t index) {
    return (uint32_t)strlen(line_at(index));
}

/* Is name the whole word word[0..length)? */
static int word_matches(const char* word, uint32_t length, const char* name) {
    uint32_t i = 0;

    for (; i < length; i++) {
        if (name[i] == '\0' || word[i] != name[i]) {
            return 0;
        }
    }

    return name[i] == '\0';
}

/* Is this word one of the names in list? */
static int word_in_list(const char* word, uint32_t length,
                        const char* const* list, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        if (word_matches(word, length, list[i])) {
            return 1;
        }
    }

    return 0;
}

/* Colour for one whole word: keyword, command, type, or plain text. */
static uint8_t word_color(const char* word, uint32_t length) {
    if (word_in_list(word, length, highlight_keywords,
                     (uint32_t)(sizeof(highlight_keywords) /
                                sizeof(highlight_keywords[0])))) {
        return COLOR_KEYWORD;
    }

    if (word_in_list(word, length, highlight_functions,
                     (uint32_t)(sizeof(highlight_functions) /
                                sizeof(highlight_functions[0])))) {
        return COLOR_FUNCTION;
    }

    if (word_in_list(word, length, highlight_commands,
                     (uint32_t)(sizeof(highlight_commands) /
                                sizeof(highlight_commands[0])))) {
        return COLOR_COMMAND;
    }

    if (word_in_list(
            word, length, highlight_types,
            (uint32_t)(sizeof(highlight_types) / sizeof(highlight_types[0])))) {
        return COLOR_TYPE;
    }

    return COLOR_TEXT;
}

/* Characters a word is built from: letters, digits and the underscore. */
static int ident_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

/* Fill colors[] with the colour of each character of a line. A double-quoted
 * string is green from its opening quote to its closing one, so anything that
 * looks like a number or a keyword inside it stays green. Outside a string a
 * run of digits (including 0x...) is a number, and an unquoted number that
 * follows a letter, as in x1, is part of that name instead. */
static void classify_line(const char* line) {
    uint32_t length = (uint32_t)strlen(line);
    uint32_t i = 0;

    while (i < length) {
        char c = line[i];

        // String literal: the quotes and everything between them.
        if (c == '"') {
            colors[i] = COLOR_STRING;
            i++;

            while (i < length) {
                char inner = line[i];
                colors[i] = COLOR_STRING;
                i++;

                if (inner == '"') {
                    break;
                }
            }
            continue;
        }

        // Comment: from the "#" to the end of the line.
        if (c == '#') {
            while (i < length) {
                colors[i] = COLOR_COMMENT;
                i++;
            }
            continue;
        }

        // Integer literal: decimal, or hex after an 0x prefix.
        if (c >= '0' && c <= '9' && !(i > 0 && ident_char(line[i - 1]))) {
            int hex = 0;

            if (c == '0' && i + 1 < length &&
                (line[i + 1] == 'x' || line[i + 1] == 'X')) {
                hex = 1;
                colors[i] = COLOR_NUMBER;
                colors[i + 1] = COLOR_NUMBER;
                i += 2;
            }

            while (i < length) {
                char digit = line[i];

                if (digit >= '0' && digit <= '9') {
                    colors[i] = COLOR_NUMBER;
                    i++;
                } else if (hex && ((digit >= 'a' && digit <= 'f') ||
                                   (digit >= 'A' && digit <= 'F'))) {
                    colors[i] = COLOR_NUMBER;
                    i++;
                } else {
                    break;
                }
            }
            continue;
        }

        // A name: one lookup decides the colour of all of it.
        if (ident_char(c) && !(c >= '0' && c <= '9')) {
            uint32_t start = i;
            uint8_t color;

            while (i < length && ident_char(line[i])) {
                i++;
            }

            color = word_color(line + start, i - start);

            for (uint32_t k = start; k < i; k++) {
                colors[k] = color;
            }
            continue;
        }

        colors[i] = COLOR_TEXT;
        i++;
    }
}

/* Bytes the file would hold, line breaks included. */
static uint32_t total_bytes(void) {
    uint32_t total = 0;

    for (uint32_t i = 0; i < line_count; i++) {
        total += line_length(i);

        if (i + 1 < line_count) {
            total++;
        }
    }

    return total;
}

/* Write a number in base 10 into out; returns its length. */
static uint32_t number_to_text(uint32_t value, char* out) {
    char digits[10];
    uint32_t count = 0;
    uint32_t length = 0;

    do {
        digits[count] = (char)('0' + (value % 10));
        count++;
        value /= 10;
    } while (value != 0);

    while (count > 0) {
        count--;
        out[length] = digits[count];
        length++;
    }

    out[length] = '\0';

    return length;
}

/* Put "text" on the end of "out"; returns the new length. */
static uint32_t append_text(char* out, uint32_t length, const char* text) {
    for (uint32_t i = 0; text[i] != '\0'; i++) {
        out[length] = text[i];
        length++;
    }

    return length;
}

/* The file's name for the title bar: whatever follows the last slash. */
static void set_title(const char* file) {
    const char* name = file;
    uint32_t length = 0;

    for (const char* p = file; *p != '\0'; p++) {
        if (*p == '/') {
            name = p + 1;
            length = 0;
        } else {
            length++;
        }
    }

    if (length == 0) {
        name = "/";
        length = 1;
    }
    if (length >= FS_NAME_MAX) {
        length = FS_NAME_MAX - 1;
    }

    memcpy(title, name, length);
    title[length] = '\0';
}

/* Draw the title bar: "Editing <name> - <bytes> bytes", black on white. */
static void draw_title(void) {
    char number[10];
    char text[64];
    uint32_t bytes = total_bytes();
    uint32_t length = 0;

    number_to_text(bytes, number);

    length = append_text(text, length, "Editing ");
    length = append_text(text, length, title);
    length = append_text(text, length, " - ");
    length = append_text(text, length, number);
    length = append_text(text, length, (bytes == 1) ? " byte" : " bytes");
    text[length] = '\0';

    screen_fill_row(0, ' ', COLOR_BAR);
    screen_puts_at(0, 0, text, COLOR_BAR);
}

/* Does this path end in ".as", the AdaScript extension? */
static int is_adascript(const char* file) {
    uint32_t length = (uint32_t)strlen(file);

    return length > 3 && file[length - 3] == '.' && file[length - 2] == 'a' &&
           file[length - 1] == 's';
}

/* Note that the lines from "from" to "to" need drawing again. */
static void mark_dirty(uint32_t from, uint32_t to) {
    if (dirty_none) {
        dirty_first = from;
        dirty_last = to;
        dirty_none = 0;
        return;
    }

    if (from < dirty_first) {
        dirty_first = from;
    }
    if (to > dirty_last) {
        dirty_last = to;
    }
}

/* Draw one line of the file on one screen row, from first_col on. */
static void draw_line(int screen_row, uint32_t index) {
    screen_fill_row(screen_row, ' ', COLOR_TEXT);

    if (index < line_count) {
        const char* line = line_at(index);
        uint32_t length = line_length(index);

        classify_line(line);

        for (int col = 0; col < TEXT_COLS; col++) {
            uint32_t source = first_col + (uint32_t)col;

            if (source >= length) {
                break;
            }

            screen_put_at(screen_row, col, line[source],
                          highlighting ? colors[source] : COLOR_TEXT);
        }
    }
}

/* Draw the visible lines, blanking where the file ends. Only an .as file is
 * coloured; any other file stays white. */
static void draw_text(void) {
    for (int row = 0; row < TEXT_ROWS; row++) {
        draw_line(TEXT_TOP + row, first_line + (uint32_t)row);
    }
}

/* Does any line of the view run past the right edge? Only the visible rows
 * are asked, so the marker costs the same whether the file is ten lines or ten
 * thousand. */
static int hidden_on_right(void) {
    uint32_t end = first_line + TEXT_ROWS;

    if (end > line_count) {
        end = line_count;
    }

    for (uint32_t i = first_line; i < end; i++) {
        if (line_length(i) > first_col + TEXT_COLS) {
            return 1;
        }
    }

    return 0;
}

/* Draw the status bar: shortcuts on the left, paging markers on the right. */
static void draw_status(void) {
    screen_fill_row(SCREEN_ROWS - 1, ' ', COLOR_BAR);
    screen_puts_at(SCREEN_ROWS - 1, 0, "^S write   ^E exit", COLOR_BAR);

    if (first_col > 0) {
        screen_put_at(SCREEN_ROWS - 1, SCREEN_COLS - 2, '<', COLOR_BAR);
    }
    if (hidden_on_right()) {
        screen_put_at(SCREEN_ROWS - 1, SCREEN_COLS - 1, '>', COLOR_BAR);
    }

    if (note[0] != '\0') {
        screen_puts_at(SCREEN_ROWS - 1, 24, note, COLOR_BAR);
    } else if (truncated) {
        screen_puts_at(SCREEN_ROWS - 1, 24, "file too large to edit",
                       COLOR_BAR);
    }
}

/* Keep the cursor on screen by paging the view one line or column at a time. */
static void keep_cursor_visible(void) {
    if (cursor_line < first_line) {
        first_line = cursor_line;
    }
    if (cursor_line >= first_line + TEXT_ROWS) {
        first_line = cursor_line - TEXT_ROWS + 1;
    }

    if (cursor_col < first_col) {
        first_col = cursor_col;
    }
    if (cursor_col >= first_col + TEXT_COLS) {
        first_col = cursor_col - TEXT_COLS + 1;
    }
}

/* Repaint what changed and park the hardware cursor at the insertion point.
 * A scrolled or freshly opened view is drawn whole; otherwise only the lines
 * an edit marked. The title carries the byte count and the status bar carries
 * the note, so both are cheap single rows and always redrawn. */
static void render(void) {
    keep_cursor_visible();

    draw_title();

    if (full_redraw || first_line != drawn_first_line ||
        first_col != drawn_first_col) {
        draw_text();
        full_redraw = 0;
    } else if (!dirty_none) {
        for (int row = 0; row < TEXT_ROWS; row++) {
            uint32_t index = first_line + (uint32_t)row;

            if (index >= dirty_first && index <= dirty_last) {
                draw_line(TEXT_TOP + row, index);
            }
        }
    }

    draw_status();

    screen_move_to(TEXT_TOP + (int)(cursor_line - first_line),
                   (int)(cursor_col - first_col));

    drawn_first_line = first_line;
    drawn_first_col = first_col;
    dirty_none = 1;
}

/* Split the file into lines; a final newline starts an empty last line. */
static void load_file(const struct fs_node* node) {
    line_count = 1;
    truncated = 0;
    line_at(0)[0] = '\0';

    if (node == 0 || node->data == 0) {
        return;
    }

    for (uint32_t i = 0; i < node->size; i++) {
        char c = node->data[i];
        char* line;
        uint32_t length;

        if (c == '\r') {
            continue;
        }

        if (c == '\n') {
            if (!grow_lines(line_count + 1)) {
                truncated = 1;
                break;
            }

            line_count++;
            line_at(line_count - 1)[0] = '\0';
            continue;
        }

        line = line_at(line_count - 1);
        length = (uint32_t)strlen(line);

        if (length < LINE_MAX) {
            line[length] = c;
            line[length + 1] = '\0';
        } else {
            truncated = 1;
        }
    }
}

/* Copy the buffer into the file. Returns 1 on success. */
static int save_file(void) {
    uint32_t size;
    char* buffer;
    uint32_t pos = 0;

    // The buffer holds what was loaded and nothing of what was cut short;
    // writing it over such a file would throw the rest away.
    if (truncated) {
        memcpy(note, "too large: not saved", 21);
        return 0;
    }

    size = total_bytes();
    buffer = (char*)kmalloc(size + 1);

    if (buffer == 0) {
        memcpy(note, "out of memory", 14);
        return 0;
    }

    for (uint32_t i = 0; i < line_count; i++) {
        uint32_t length = line_length(i);

        memcpy(buffer + pos, line_at(i), length);
        pos += length;

        if (i + 1 < line_count) {
            buffer[pos] = '\n';
            pos++;
        }
    }
    buffer[pos] = '\0';

    int written = fs_write(path, buffer, size) != 0;

    kfree(buffer);

    if (written) {
        memcpy(note, "written", 8);
    } else {
        memcpy(note, "write failed", 13);
    }

    return written;
}

/* Move the cursor to the end of its line if the line got shorter. */
static void clamp_column(void) {
    uint32_t length = line_length(cursor_line);

    if (cursor_col > length) {
        cursor_col = length;
    }
}

/* Insert one character at the cursor. */
static void insert_char(char c) {
    char* line = line_at(cursor_line);
    uint32_t length = (uint32_t)strlen(line);

    if (length >= LINE_MAX) {
        return;
    }

    for (uint32_t i = length + 1; i > cursor_col; i--) {
        line[i] = line[i - 1];
    }

    line[cursor_col] = c;
    cursor_col++;
}

/* Enter: break the line at the cursor and start a new one. */
static void split_line(void) {
    char* line;
    char* next;
    uint32_t tail;

    // The break needs one more line than the buffer holds; without the room
    // the key does nothing instead of running past the last line.
    if (!grow_lines(line_count + 1)) {
        return;
    }

    line = line_at(cursor_line);

    for (uint32_t i = line_count; i > cursor_line + 1; i--) {
        memcpy(line_at(i), line_at(i - 1), LINE_SIZE);
    }

    line_count++;

    next = line_at(cursor_line + 1);
    tail = (uint32_t)strlen(line + cursor_col);
    memcpy(next, line + cursor_col, tail + 1);
    line[cursor_col] = '\0';

    cursor_line++;
    cursor_col = 0;
}

/* Backspace: delete the character before the cursor, joining lines. */
static void delete_char(void) {
    char* line = line_at(cursor_line);

    if (cursor_col > 0) {
        for (uint32_t i = cursor_col - 1; line[i] != '\0'; i++) {
            line[i] = line[i + 1];
        }

        cursor_col--;
        return;
    }

    if (cursor_line == 0) {
        return;
    }

    char* previous = line_at(cursor_line - 1);
    uint32_t previous_length = (uint32_t)strlen(previous);
    uint32_t length = (uint32_t)strlen(line);

    if (previous_length + length > LINE_MAX) {
        return;
    }

    memcpy(previous + previous_length, line, length + 1);

    for (uint32_t i = cursor_line; i + 1 < line_count; i++) {
        memcpy(line_at(i), line_at(i + 1), LINE_SIZE);
    }

    line_count--;
    cursor_line--;
    cursor_col = previous_length;
}

/* One line up, keeping the column inside the shorter line. */
static void move_up(void) {
    if (cursor_line == 0) {
        return;
    }

    cursor_line--;
    clamp_column();
}

/* One line down, keeping the column inside the shorter line. */
static void move_down(void) {
    if (cursor_line + 1 >= line_count) {
        return;
    }

    cursor_line++;
    clamp_column();
}

/* One cell left, wrapping to the end of the line above. */
static void move_left(void) {
    if (cursor_col > 0) {
        cursor_col--;
        return;
    }

    if (cursor_line > 0) {
        cursor_line--;
        cursor_col = line_length(cursor_line);
    }
}

/* One cell right, wrapping to the start of the line below. */
static void move_right(void) {
    if (cursor_col < line_length(cursor_line)) {
        cursor_col++;
        return;
    }

    if (cursor_line + 1 < line_count) {
        cursor_line++;
        cursor_col = 0;
    }
}

/* Run the editor on one file until Ctrl+E. */
void editor_open(const char* file) {
    struct fs_node* node;
    uint32_t length = (uint32_t)strlen(file);

    if (length == 0 || length >= FS_PATH_MAX) {
        print("Error: that file name is not usable.\n");
        return;
    }

    node = fs_lookup(file);

    if (node != 0) {
        if (node->kind == FS_DIR) {
            print("Error: that path is a directory.\n");
            return;
        }
    } else if (!fs_can_write(file)) {
        return;
    }

    if (!grow_lines(LINES_INITIAL)) {
        print("Error: out of memory.\n");
        return;
    }

    memcpy(path, file, length + 1);
    set_title(file);
    highlighting = is_adascript(file);
    note[0] = '\0';

    cursor_line = 0;
    cursor_col = 0;
    first_line = 0;
    first_col = 0;
    dirty_none = 1;
    full_redraw = 1;
    drawn_first_line = 0;
    drawn_first_col = 0;
    load_file(node);

    screen_save(saved_cells, &saved_row, &saved_col);

    clock_pause();

    for (;;) {
        render();

        int key = keyboard_getchar();

        note[0] = '\0';

        if (key == KEY_CTRL_E) {
            break;
        }
        if (key == KEY_CTRL_S) {
            save_file();
        } else if (key == '\n') {
            uint32_t at = cursor_line;

            split_line();

            // Everything below the break moved down one row.
            if (cursor_line != at) {
                mark_dirty(at, line_count - 1);
            }
        } else if (key == '\b') {
            uint32_t at = cursor_line;
            uint32_t lines_before = line_count;

            delete_char();

            if (line_count != lines_before) {
                // Two lines became one: the rest shifted up a row.
                mark_dirty(at > 0 ? at - 1 : 0, line_count - 1);
            } else {
                mark_dirty(cursor_line, cursor_line);
            }
        } else if (key == KEY_UP) {
            move_up();
        } else if (key == KEY_DOWN) {
            move_down();
        } else if (key == KEY_LEFT) {
            move_left();
        } else if (key == KEY_RIGHT) {
            move_right();
        } else if (key >= ' ' && key < 128) {
            insert_char((char)key);
            mark_dirty(cursor_line, cursor_line);
        }
    }

    screen_restore(saved_cells, saved_row, saved_col);

    clock_resume();

    kfree(lines);
    lines = 0;
    line_capacity = 0;
    line_count = 0;
}
