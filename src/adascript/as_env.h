#ifndef ADAOS_ADASCRIPT_ENV_H
#define ADAOS_ADASCRIPT_ENV_H

#include "as_event.h"
#include "as_value.h"

// The AdaScript environment: the variables a running script can see, kept in a
// linked list with the newest first, plus the flags that carry a break,
// continue, return or error out of a block. The environment is built for one
// run, so scripts do not leak variables into each other.

/* The mode a script declares on its first line. It fixes which statements the
 * script may use: screen scripts draw cells, CLI scripts read and print. */
enum as_script_mode {
    AS_MODE_NONE = 0,  // no mode has been declared
    AS_MODE_SCREEN,
    AS_MODE_CLI,
};

/* One variable in RAM. */
struct as_var {
    char name[AS_NAME_MAX];
    struct as_value val;
    struct as_var* next;  // next variable in the environment
};

/* Limits for script-defined functions: how many one script may define, how
 * many parameters one function may take, and how many calls may be active at
 * once. The last one also bounds recursion, so a runaway function stops with
 * an error instead of running the task off its stack. */
#define AS_MAX_FUNCS 4
#define AS_MAX_PARAMS 3
#define AS_MAX_CALL_DEPTH 8

/* One declared parameter of a function. */
struct as_func_param {
    char name[AS_NAME_MAX];
    enum as_type type;
    enum as_type elem;
};

/* One script-defined function. Its body is a slice of the script's prepared
 * lines, kept the way a listener body is, so it costs no memory of its own. */
struct as_func_def {
    int defined;
    char name[AS_NAME_MAX];
    int param_count;
    struct as_func_param params[AS_MAX_PARAMS];
    int body_start;  // first line of the body
    int body_end;    // last line of the body, before body_start when empty
};

/* Execution environment and symbol table. */
struct as_env {
    struct as_var* vars;  // current variables, newest first

    /* A function call suspends the caller's variables here and works on a
     * fresh list, so its parameters and `define`s are local to the call. A
     * lookup continues into the suspended lists, which is how a function
     * reads the script's variables. */
    struct as_var* frames[AS_MAX_CALL_DEPTH];
    int frame_count;

    struct as_func_def funcs[AS_MAX_FUNCS];  // functions the script defined
    int func_depth;                          // function calls running now
    int return_flag;      // set by "return value" inside a function
    struct as_value return_value;  // what that return hands back

    int error;
    int exit_flag;
    int break_flag;
    int continue_flag;
    int loop_depth;
    int block_depth;  // blocks running right now, to bound the recursion
    int error_line;  // where the error happened
    int error_col;
    char error_text[AS_LINE_MAX];  // and how to explain it
    int cur_line;                  // the statement being run, kept up
    int cur_col;                   // to date by as_exec_block()
    enum as_script_mode script_mode;  // mode declared by the first statement
    int screen_mode;  // the run owns the screen and must give it back
    uint16_t* saved_cells;  // the shell's text cells while it does
    int saved_row;          // and the cursor, top row and cursor visibility
    int saved_col;
    int saved_top;

    struct as_line* lines;  // prepared program the listener bodies live in
    struct as_listener listeners[AS_EVENT_COUNT];  // registered handlers
    int cursor_fixed;  // "cursorconf fixed true": arrow keys leave it alone
    int in_handler;    // 1 while a listener body runs
    int cancel_flag;   // set by a handler's "cancel" statement
};

/* Find a variable by name: the current call's variables first, then those of
 * the calls above it, ending with the script's own. */
struct as_var* as_env_lookup(struct as_env* env, const char* name);

/* Find a function the script defined, or 0 when there is no such name. */
struct as_func_def* as_env_function(struct as_env* env, const char* name);

/* Claim a slot for a new function, or 0 when the script already defines that
 * name or as many functions as it may. */
struct as_func_def* as_env_add_function(struct as_env* env, const char* name);

/* Register a variable in the current call; an existing one there is
 * re-initialised, so a `define` inside a loop or an `if` body does not fail on
 * its second pass. A name that only exists further out is shadowed. */
struct as_var* as_env_define(struct as_env* env, const char* name,
                             enum as_type type, enum as_type elem_type);

/* Unregister a variable from RAM and free its memory, wherever it lives: the
 * current call first, then the calls above it. */
int as_env_delete(struct as_env* env, const char* name);

/* Free all variables remaining in RAM. */
void as_env_cleanup(struct as_env* env);

/* Parse type name string like "int8", "string", "uint32[]". */
int as_parse_type(const char* s, enum as_type* out_type,
                  enum as_type* out_elem);

#endif /* ADAOS_ADASCRIPT_ENV_H */
