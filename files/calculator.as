# AdaScript Calculator
#
# Type the numbers and operators, or move the cursor over a button with the
# arrow keys and press Enter. C or Backspace removes the last digit, A clears
# everything, and Ctrl+E leaves the calculator.
#
# The digits are kept exactly as they were typed, so neither the display nor
# the backspace key loses a digit to rounding: only a calculation itself goes
# through floating point.

mode screen

# The buttons, read left to right and top to bottom.
define labels: string[] = { "C", "A", "^", "/", "7", "8", "9", "*", "4", "5", "6", "-", "1", "2", "3", "+", "0", "00", ".", "=" }

define acc: float = 0              # the left side of a waiting operation
define digits: int32 = 0           # the digits typed so far, without the point
define decimals: int32 = 0         # how many of them are after the point
define has_dot: bool = false
define entering: bool = false      # a number is being typed
define pending: bool = false       # an operation waits for its right side
define fresh_result: bool = false  # the display shows a finished result
define failed: bool = false        # the last calculation could not be done
define op: string = ""
define show: string = "0"
define sel_r: int32 = 2
define sel_c: int32 = 1

# The frame, in the same double-line box characters the Tetris game draws:
# � � � � corners, � and � for the edges.
writecell 3 28 "�" color white
writecell 3 53 "�" color white
writecell 22 28 "�" color white
writecell 22 53 "�" color white
writecell 4 29 "�" color white
writecell 4 52 "�" color white
writecell 6 29 "�" color white
writecell 6 52 "�" color white

define i: int32 = 29
while i <= 52 do
  writecell 3 i "�" color white
  writecell 22 i "�" color white
  i = i + 1
endwhile

i = 30
while i <= 51 do
  writecell 4 i "�" color white
  writecell 6 i "�" color white
  i = i + 1
endwhile

i = 4
while i <= 21 do
  writecell i 28 "�" color white
  writecell i 53 "�" color white
  i = i + 1
endwhile

writecell 5 29 "�" color white
writecell 5 52 "�" color white
writecell 5 31 "0" color lightgreen

# The buttons: four columns and five rows, centred in the frame.
i = 0
while i < 20 do
  define r: int32 = i / 4
  define c: int32 = i - r * 4
  writecell (8 + r * 3) (32 + c * 6) labels[i] color lightgray
  i = i + 1
endwhile

writecell 24 15 "Arrows move, Enter presses, Bksp deletes, ^E quits" color darkgray

cursorconf visible true
cursorconf fixed false
setcursor 14 38

# An arrow key asks for a one-cell move; the handler cancels it and jumps the
# cursor to the middle of the next button instead.
on cursormove get row column do
  cancel

  define cr: int32 = 8 + sel_r * 3
  define cc: int32 = 32 + sel_c * 6

  if column != cc then
    if column > cc then
      if sel_c < 3 then
        sel_c = sel_c + 1
      endif
    else
      if sel_c > 0 then
        sel_c = sel_c - 1
      endif
    endif
  else
    if row > cr then
      if sel_r < 4 then
        sel_r = sel_r + 1
      endif
    else
      if sel_r > 0 then
        sel_r = sel_r - 1
      endif
    endif
  endif

  setcursor (8 + sel_r * 3) (32 + sel_c * 6)
endon

on keypress get key do
  define act: string = ""
  define slot: int32 = find labels key

  # A button's own key selects it and presses it.
  if slot >= 0 then
    sel_r = slot / 4
    sel_c = slot - sel_r * 4
    act = key
  endif

  # Enter and Space press the button the cursor is on, and Backspace is the
  # same as the C button.
  if key == "Enter" or key == "Space" then
    act = labels[sel_r * 4 + sel_c]
  endif
  if key == "Backspace" then
    act = "C"
  endif

  if act == "" then
    # Not a button: leave the calculator as it is.
  else if act == "A" then
    acc = 0
    digits = 0
    decimals = 0
    has_dot = false
    entering = false
    pending = false
    fresh_result = false
    failed = false
    op = ""
  else
    # Every other key starts a new sum after an error.
    if failed then
      acc = 0
      digits = 0
      decimals = 0
      has_dot = false
      entering = false
      pending = false
      fresh_result = false
      failed = false
      op = ""
    endif

    if act == "C" then
      # Take away the last thing typed: a digit, or the point itself.
      if entering then
        if decimals > 0 then
          digits = digits / 10
          decimals = decimals - 1
        else if has_dot then
          has_dot = false
        else
          digits = digits / 10
        endif
      endif
    else if isnumeric act then
      if not entering then
        digits = 0
        decimals = 0
        has_dot = false
        entering = true
        fresh_result = false
      endif

      # "00" is two zero digits; every other button is one digit.
      define digit: int32 = toint act
      define count: int32 = lengthof act
      define j: int32 = 0
      while j < count do
        # Nine digits fit an int32 with room to grow; the tenth is dropped
        # instead of quietly wrapping the number around.
        if digits > 99999999 then
          break
        endif
        digits = digits * 10 + digit
        if has_dot then
          decimals = decimals + 1
        endif
        j = j + 1
      endwhile
    else if act == "." then
      if not entering then
        digits = 0
        decimals = 0
        entering = true
        fresh_result = false
      endif
      if not has_dot then
        has_dot = true
      endif
    else
      # An operator or "=": work out the number that was typed first.
      define entry: float = 0
      if decimals > 0 then
        define scale: float = 1
        define j: int32 = 0
        while j < decimals do
          scale = scale * 10
          j = j + 1
        endwhile
        entry = digits / scale
      else
        entry = digits
      endif

      if pending then
        # A second operator with nothing typed after it only replaces the
        # first; otherwise the waiting operation is finished now.
        if entering then
          if op == "+" then
            acc = acc + entry
          else if op == "-" then
            acc = acc - entry
          else if op == "*" then
            acc = acc * entry
          else if op == "/" then
            if entry == 0 then
              failed = true
            else
              acc = acc / entry
            endif
          else if op == "^" then
            define power: int32 = toint entry
            if entry != power then
              # Only whole powers: 2^3 is a multiplication, 2^0.5 is not one.
              failed = true
            else if power < 0 then
              failed = true
            else
              define base: float = acc
              define raised: float = 1
              define steps: int32 = power
              define j: int32 = 0
              while j < steps do
                raised = raised * base
                j = j + 1
              endwhile
              acc = raised
            endif
          endif
        endif
      else if not fresh_result then
        # The number typed so far is the left side of the new operation; after
        # "=" the result already is.
        acc = entry
      endif

      if failed then
        # The display says Error and the next key starts again.
      else if act == "=" then
        op = ""
        pending = false
        entering = false
        has_dot = false
        decimals = 0
        digits = 0
        fresh_result = true
      else
        op = act
        pending = true
        entering = false
        fresh_result = false
      endif
    endif
  endif

  # Turn the state into the text on the display.
  if failed then
    show = "Error"
  else if entering then
    define whole: int32 = digits
    define j: int32 = 0
    while j < decimals do
      whole = whole / 10
      j = j + 1
    endwhile
    show = tostring whole
    if has_dot then
      show = show + "."
      if decimals > 0 then
        define place: int32 = 1
        j = 0
        while j < decimals - 1 do
          place = place * 10
          j = j + 1
        endwhile
        j = decimals
        while j > 0 do
          show = show + tostring ((digits / place) % 10)
          place = place / 10
          j = j - 1
        endwhile
      endif
    endif
  else
    show = tostring acc
  endif

  # A result past what the display can hold is an error, not "inf".
  if not failed then
    if show == "inf" or show == "nan" then
      failed = true
      show = "Error"
    endif
  endif

  erasecell 5 30 5 51
  erasecell 7 29 7 52

  define start: int32 = 51 - lengthof show
  if start < 31 then
    start = 31
  endif
  writecell 5 start show color lightgreen

  # While an operation waits, show it above the keys: "12 +".
  if pending then
    if not failed then
      define waiting: string = tostring acc + " " + op
      define at: int32 = 51 - lengthof waiting
      if at < 31 then
        at = 31
      endif
      writecell 7 at waiting color darkgray
    endif
  endif

  setcursor (8 + sel_r * 3) (32 + sel_c * 6)
endon

keepalive
