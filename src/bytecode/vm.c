#include "vm.h"

#include <stdlib.h>

#include "value.h"

static bool report(Diagnostic *diagnostic, SourcePosition position, const char *category,
                   const char *message)
{
    *diagnostic = (Diagnostic){position, category, message};
    return false;
}

static bool run_instructions(const Bytecode *bytecode, Value *stack, Value *slots,
                             FILE *output, Diagnostic *diagnostic)
{
    size_t height = 0;
    size_t pc = 0;
    while (pc < bytecode->count) {
        Instruction instruction = bytecode->code[pc++];
        size_t operand = instruction.operand;
        const char *error = NULL;
        switch (instruction.opcode) {
        case BC_CONSTANT: {
            if (operand >= bytecode->constant_count || height == bytecode->count) {
                goto invalid;
            }
            Literal literal = bytecode->constants[operand];
            error = value_literal(literal.token, literal.negative, &stack[height++]);
            break;
        }
        case BC_LOAD:
            if (operand >= bytecode->slot_count || height == bytecode->count ||
                slots[operand].type == TYPE_INVALID) {
                goto invalid;
            }
            stack[height++] = slots[operand];
            break;
        case BC_STORE:
            if (operand >= bytecode->slot_count || height == 0) {
                goto invalid;
            }
            slots[operand] = stack[--height];
            break;
        case BC_POP:
            if (height == 0) {
                goto invalid;
            }
            --height;
            break;
        case BC_NEGATE:
            if (height == 0 || stack[height - 1].type != TYPE_INT) {
                goto invalid;
            }
            error = value_negate(stack[height - 1], &stack[height - 1]);
            break;
        case BC_ADD:
        case BC_SUBTRACT:
        case BC_MULTIPLY:
        case BC_DIVIDE:
        case BC_EQUAL:
        case BC_NOT_EQUAL:
        case BC_LESS:
        case BC_LESS_EQUAL:
        case BC_GREATER:
        case BC_GREATER_EQUAL:
            if (height < 2) {
                goto invalid;
            }
            --height;
            error = value_binary(bytecode_binary_operator(instruction.opcode),
                                 stack[height - 1], stack[height], &stack[height - 1]);
            break;
        case BC_JUMP:
            if (operand >= bytecode->count) {
                goto invalid;
            }
            pc = operand;
            break;
        case BC_JUMP_IF_FALSE:
            if (operand >= bytecode->count || height == 0 || stack[height - 1].type != TYPE_BOOL) {
                goto invalid;
            }
            if (!stack[--height].as.boolean) {
                pc = operand;
            }
            break;
        case BC_PRINT:
            if (operand > height) {
                goto invalid;
            }
            height -= operand;
            if (!value_print_line(output, stack + height, operand)) {
                error = "could not write output";
            }
            break;
        case BC_HALT:
            if (height != 0) {
                goto invalid;
            }
            return true;
        default:
            goto invalid;
        }
        if (error) {
            return report(diagnostic, instruction.position, "Runtime Error", error);
        }
        continue;

    invalid:
        return report(diagnostic, instruction.position, "Internal Error", "invalid bytecode instruction");
    }
    return report(diagnostic, (SourcePosition){1, 1}, "Internal Error", "bytecode ran past its end");
}

bool vm_run(const Bytecode *bytecode, FILE *output, Diagnostic *diagnostic)
{
    /* A compiled instruction pushes at most one value. Loops and branches
       balance their stack effects, so the instruction count bounds the stack. */
    Value *stack = calloc(bytecode->count, sizeof(*stack));
    Value *slots = bytecode->slot_count ? calloc(bytecode->slot_count, sizeof(*slots)) : NULL;
    if (!stack || (bytecode->slot_count && !slots)) {
        free(stack);
        free(slots);
        return report(diagnostic, (SourcePosition){1, 1}, "Internal Error", "not enough memory for the VM");
    }
    bool success = run_instructions(bytecode, stack, slots, output, diagnostic);
    free(stack);
    free(slots);
    return success;
}
