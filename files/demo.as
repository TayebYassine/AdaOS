# AdaScript Demonstration Script CLI Mode

mode cli

# Variables and types
define a: int8 = 14
define b: string = "John"
define c: uint16
define d: string = null
define e: bool = true

# Arrays
define w: uint32[] = { 10, 20, 30 }
define names: string[] = { "Alice", "Bob", "Charlie" }

print "Array w:", w endl
print "Array w length:", sizeof w endl
print "First element w[0]:", w[0] endl
print "Second element w[1]:", w[1] endl

# Numeric loop
define i: uint8 = 0
for i from 0 to 3 step 1 do
  print "Counter i is: " + i endl
endfor

# Array iteration loop
for j in names do:
  print "Hello, " + j + "!" endl
endfor

# Conditions (if / else)
define score: int32 = 85
if score >= 90 do
  print "Grade: A" endl
else if score >= 80 do
  print "Grade: B" endl
else
  print "Grade: C" endl
endif

# While loop
define count: int32 = 3
print "Countdown: "
while count > 0 do
  print count
  count = count - 1
  if count > 0 do
    print ", "
  endif
  sleep 1
endwhile

print endl

# System commands
print "Working directory:", pwd endl

# User input
print "How old are you (0 to 127)? "
input a typeof uint8
print "What is your name (1 to 10 characters)? "
input b typeof string range 1 10
print "Pick a port (0 to 65535): "
input c typeof uint16
print "Married (0 = no, 1 = yes)? "
input e typeof bool

print "Age:", a endl
print "Name:", b endl
print "Port:", c endl
print "Married:", e endl

# Built-in functions, called by name without parentheses
define word: string = "AdaOS"
print "lengthof word:", lengthof word endl
print "toupper word:", toupper word endl
print "startswith:", startswith word "Ada" endl
print "find OS:", find word "OS" endl
print "tostring 123:", tostring 123 endl
print "toint 42:", toint "42" endl

# Functions: define them before use, then call by name without parentheses
function add a: int32 b: int32 do
  return a + b
endfunc

function describe n: int32 do
  define kind: string = "even"
  if n % 2 != 0 do
    kind = "odd"
  endif
  return tostring n + " is " + kind
endfunc

print "add 2 3:", add 2 3 endl
print describe 7 endl
print describe 10 endl

# Repeat ... until tests after the body, so the body runs at least once
define tries: int32 = 0
repeat
  tries += 1
until tries >= 3
print "tries:", tries endl

# Push and pop grow and shrink an array
push w 40
push w 50
pop w
print "Array w after push and pop:", w endl

print "sqrt 81:", sqrt 81 endl
print "substr AdaOS 0 3:", substr "AdaOS" 0 3 endl

# Variables deletion
delete a
delete b

print "Execution done." endl
