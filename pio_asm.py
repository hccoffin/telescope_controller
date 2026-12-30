from enum import IntEnum

def instr_string(instr: int):
    return f"0x{instr:04x}"


class JmpCondition(IntEnum):
    NONE = 0b000
    NOT_X = 0b001
    DEC_X = 0b010
    NOT_Y = 0b011
    DEC_Y = 0b100
    X_NEQ_Y = 0b101
    PIN = 0b110
    NOT_OSRE = 0b111

def pio_jmp(address: int, *, delay_side_set: int = 0, jmp_condition: JmpCondition = JmpCondition.NONE):
    assert(address >= 0 and address < 32)
    assert(delay_side_set >= 0 and delay_side_set < 32)
    return (0b000 << 13) | (delay_side_set << 8) | (jmp_condition << 5) | address


class InSource(IntEnum):
    PINS = 0b000
    X = 0b001
    Y = 0b010
    NULL = 0b011
    ISR = 0b110
    OSR = 0b111

def pio_in(source: InSource, bit_count: int, *, delay_side_set: int = 0):
    assert(bit_count >= 1 and bit_count <= 32)
    assert(delay_side_set >= 0 and delay_side_set < 32)
    return (0b010 << 13) | (delay_side_set << 8) | (source << 5) | (bit_count % 32)


class OutDestination(IntEnum):
    PINS = 0b000
    X = 0b001
    Y = 0b010
    NULL = 0b011
    PIN_DIRS = 0b100
    PC = 0b101
    ISR = 0b110
    EXEC = 0b111

def pio_out(destination: OutDestination, bit_count: int, *, delay_side_set: int = 0):
    assert(bit_count >= 1 and bit_count <= 32)
    assert(delay_side_set >= 0 and delay_side_set < 32)
    return (0b011 << 13) | (delay_side_set << 8) | (destination << 5) | (bit_count % 32)


class MovSource(IntEnum):
    PINS = 0b000
    X = 0b001
    Y = 0b010
    NULL = 0b011
    STATUS = 0b101
    ISR = 0b110
    OSR = 0b111

class MovDestination(IntEnum):
    PINS = 0b000
    X = 0b001
    Y = 0b010
    EXEC = 0b100
    PC = 0b101
    ISR = 0b110
    OSR = 0b111

class MovOperation(IntEnum):
    NONE = 0b00
    INVERT = 0b01
    BIT_REVERSE = 0b10

def pio_mov(source: MovSource, destination: MovDestination, *, operation: MovOperation = MovOperation.NONE, delay_side_set: int = 0):
    assert(delay_side_set >= 0 and delay_side_set < 32)
    return (0b101 << 13) | (delay_side_set << 8) | (destination << 5) | (operation << 3) | (source) 


class SetDestination(IntEnum):
    PINS = 0b000
    X = 0b001
    Y = 0b010
    PIN_DIRS = 0b100

def pio_set(destination: SetDestination, data: int, *, delay_side_set: int = 0):
    assert(delay_side_set >= 0 and delay_side_set < 32)
    assert(data >= 0 and data < 32)
    return (0b111 << 13) | (delay_side_set << 8) | (destination << 5) | data


instrs = [0 for _ in range(32)]
# output 
# .wrap_target
output = 0
instrs[output] = pio_in(InSource.Y, 32)
instrs[output + 1] = pio_in(InSource.X, 32)

# update_state (6 instructions including jump table). The program gets back to update_state every 11 clock cycles no matter which branch is taken
update_state = output + 2
instrs[update_state] = pio_jmp(update_state + 1, jmp_condition=JmpCondition.DEC_X)
instrs[update_state + 1] = pio_out(OutDestination.ISR, 2)
instrs[update_state + 2] = pio_in(InSource.PINS, 2)
instrs[update_state + 3] = pio_mov(MovSource.ISR, MovDestination.OSR, operation=MovOperation.INVERT)
instrs[update_state + 4] = pio_mov(MovSource.OSR, MovDestination.PC)

# decrement (4 instructions including output before back to update_state)
decrement = update_state + 5
instrs[decrement] = pio_jmp(decrement + 1, jmp_condition=JmpCondition.DEC_Y)
instrs[decrement + 1] = pio_jmp(output)

# increment (5 instructions including output before back to update_state)
increment = decrement + 2
instrs[increment] = pio_mov(MovSource.Y, MovSource.Y, operation=MovOperation.INVERT)
instrs[increment + 1] = pio_jmp(increment + 2, jmp_condition=JmpCondition.DEC_Y)
instrs[increment + 2] = pio_mov(MovSource.Y, MovSource.Y, operation=MovOperation.INVERT)
print('wrap', increment + 2)
# .wrap

# jump table
# incrementing:
# A: 0110(0)
# B: 0011(0)
# (osr inverted to get 5th bit to 1) 11 -> 10 -> 00 -> 01 -> 11
jump_table = 15
instrs[jump_table] = pio_jmp(update_state)  # this instruction should be unreachable

# no change jump to update_state
instrs[0b1_0000] = pio_jmp(update_state, delay_side_set=5)  # 16
instrs[0b1_0101] = pio_jmp(update_state, delay_side_set=5)  # 21
instrs[0b1_1010] = pio_jmp(update_state, delay_side_set=5)  # 26
instrs[0b1_1111] = pio_jmp(update_state, delay_side_set=5)  # 31

# invalid (both at once) jump to update_state as if nothing bad happened
instrs[0b1_0011] = pio_jmp(update_state, delay_side_set=5)  # 19
instrs[0b1_0110] = pio_jmp(update_state, delay_side_set=5)  # 22
instrs[0b1_1001] = pio_jmp(update_state, delay_side_set=5)  # 25
instrs[0b1_1100] = pio_jmp(update_state, delay_side_set=5)  # 28

# jump to increment
instrs[0b1_1110] = pio_jmp(increment)  # 30
instrs[0b1_1000] = pio_jmp(increment)  # 24
instrs[0b1_0001] = pio_jmp(increment)  # 17
instrs[0b1_0111] = pio_jmp(increment)  # 23

# jump to decrement
instrs[0b1_1101] = pio_jmp(decrement, delay_side_set=1)  # 29
instrs[0b1_0100] = pio_jmp(decrement, delay_side_set=1)  # 20
instrs[0b1_0010] = pio_jmp(decrement, delay_side_set=1)  # 18
instrs[0b1_1011] = pio_jmp(decrement, delay_side_set=1)  # 27

print("{")
for i in range(len(instrs)):
    print(f"\t{instr_string(instrs[i])},  // {i}")
print("}")


# tests
assert(instr_string(pio_jmp(10, delay_side_set=0, jmp_condition=JmpCondition.DEC_X)) == "0x004a")
assert(instr_string(pio_jmp(9, delay_side_set=4, jmp_condition=JmpCondition.NONE)) == "0x0409")

assert(instr_string(pio_in(InSource.Y, 32)) == "0x4040")

assert(instr_string(pio_out(OutDestination.ISR, 2)) == "0x60c2")

assert(instr_string(pio_mov(MovSource.ISR, MovDestination.OSR, operation=MovOperation.INVERT)) == "0xa0ee")
assert(instr_string(pio_mov(MovSource.OSR, MovDestination.PC)) == "0xa0a7")
assert(instr_string(pio_mov(MovSource.X, MovDestination.X, operation=MovOperation.BIT_REVERSE)) == "0xa031")
assert(instr_string(pio_mov(MovSource.STATUS, MovDestination.PC, operation=MovOperation.INVERT)) == "0xa0ad")
assert(instr_string(pio_mov(MovSource.Y, MovDestination.Y, operation=MovOperation.INVERT)) == "0xa04a")

assert(instr_string(pio_set(SetDestination.X, 0)) == "0xe020")
assert(instr_string(pio_set(SetDestination.X, 1)) == "0xe021")
