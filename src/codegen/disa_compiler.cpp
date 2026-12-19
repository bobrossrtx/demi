#include "disa_compiler.hpp"
#include "../isa/encoding.hpp"
#include <algorithm>
#include <cstring>
#include <iostream>

namespace CodeGen {

// Single source of truth for instruction lengths is demi::isa (G1).
// Encodings are mode-invariant (G2): one table covers both VM modes, so
// the linear walk needs no mode parameter.
size_t get_instruction_length([[maybe_unused]] uint8_t opcode_byte, const uint8_t* program, size_t pos, size_t size) {
    return demi::isa::instruction_length_at(program, pos, size);
}

// --- Track VM register state in x86 registers ---

struct VirtualRegState {
    X86Register phys;
    bool loaded;
    bool dirty;
};

// --- Main compilation ---

std::vector<uint8_t> DISAToX86Compiler::compile_program(const std::vector<uint8_t>& disa_bytecode,
                                                         uint32_t entry_point,
                                                         const std::vector<std::pair<size_t, uint32_t>>* line_map,
                                                         bool is_64bit,
                                                         const std::vector<uint8_t>* rodata) {
    current_program = &disa_bytecode;
    extern_fixups_.clear();
    encoder.clear();
    encoder.set_64bit(is_64bit);
    reg_alloc.reset_for_new_function();
    reg_alloc.set_64bit(is_64bit);
    jump_targets.clear();
    call_target_addresses.clear();
    function_labels.clear();
    function_addresses.clear();
    reg_state_map.clear();
    spill_slots.clear();
    slot_contains_valid.clear();
    function_has_calls = false;
    bytecode_line_map = line_map;
    dwarf_line_entries.clear();
    function_native_entries_.clear();

    // Deterministic slots for VM R0-R7 (argument/return registers) — every
    // function allocates them FIRST so their frame offsets are identical.
    // emit_callee_prologue copies the caller's values (via the copy area)
    // into these slots; translate_call forwards the callee's R0 back.
    for (uint8_t v = 0; v < 8; ++v) {
        ensure_spill_slot(v);
    }

    if (disa_bytecode.empty()) return {};

    // Clamp entry_point to valid range
    if (entry_point >= disa_bytecode.size()) {
        entry_point = 0;
    }

    scan_for_jump_targets(disa_bytecode);

    // Shared INT80 runtime, emitted after all translated code (see the end
    // of compile_program). If this program contains any INT80 instruction,
    // reserve its label now so call-site stubs can take its address.
    if (encoder.is_64bit()) {
        int80_runtime_label_ = encoder.create_label();
        int80_runtime_emitted_ = false;
        int80_used_ = false;
    }

    // Pre-scan the bytecode for every CALL target so function boundaries
    // are known BEFORE the linear walk reaches them (the walk emits the
    // callee frame at each boundary; a target discovered mid-walk — e.g. a
    // function placed before its caller, as with namespaced .dem functions
    // after the entry trampoline — would otherwise be translated without
    // its callee frame).
    {
        size_t pos = 0;
        while (pos < disa_bytecode.size()) {
            uint8_t op = disa_bytecode[pos];
            size_t len = get_instruction_length(op, disa_bytecode.data(), pos, disa_bytecode.size());
            if (len == 0) len = 1;
            if (op == static_cast<uint8_t>(Opcode::CALL) && pos + 5 <= disa_bytecode.size()) {
                uint32_t target = static_cast<uint32_t>(disa_bytecode[pos + 1]) |
                                  (static_cast<uint32_t>(disa_bytecode[pos + 2]) << 8) |
                                  (static_cast<uint32_t>(disa_bytecode[pos + 3]) << 16) |
                                  (static_cast<uint32_t>(disa_bytecode[pos + 4]) << 24);
                call_target_addresses[static_cast<size_t>(target)] = true;
            }
            pos += len;
        }
    }

    emit_function_prologue();

    // Emit data initialization for the entire bytecode (code + data)
    // Even when entry_point=0, data may be interleaved with or follow code.
    emit_data_initialization(disa_bytecode, entry_point);

    // Compile code starting from entry_point
    current_bytecode_pos = entry_point;
    while (current_bytecode_pos < disa_bytecode.size()) {
        auto jt_it = jump_targets.find(current_bytecode_pos);
        if (jt_it != jump_targets.end()) {
            // Bind the label BEFORE the callee prologue so CALLs (which jump
            // to the label) enter at the prologue, not after it.
            // A bound label is a control-flow merge point — code can arrive
            // here from a jump with arbitrary register states, so any cached
            // register associations from the fallthrough path are invalid.
            // (For fallthrough-only arrival the values are in the spill
            // slots, so clearing just forces reloads — always correct.)
            flush_all_registers();
            clear_cached_registers();
            encoder.bind_label(jt_it->second.x86_label);
        }
        // Function entries (CALL targets) get a callee-side frame: the CALL
        // pushes the return address first, so the frame builds below it and
        // emit_function_epilogue's ret finds the return address at [rsp]
        // after unwinding. The entry point itself already got
        // emit_function_prologue() above — skip it to avoid a double frame.
        // The callee frame always saves the full register set, so mark the
        // function as call-containing to keep the epilogue's pops symmetric.
        if (current_bytecode_pos != static_cast<size_t>(entry_point) &&
            call_target_addresses.count(current_bytecode_pos)) {
            function_has_calls = true;
            // D3: record the function's native code offset for the ELF
            // emitter's per-function symbol table (bytecode pos -> native).
            function_native_entries_.push_back(
                {current_bytecode_pos, encoder.size()});
            emit_callee_prologue();
        }

        uint8_t opcode_byte = disa_bytecode[current_bytecode_pos];
        Opcode opcode = static_cast<Opcode>(opcode_byte);
        const uint8_t* operands = (current_bytecode_pos + 1 < disa_bytecode.size())
                                  ? &disa_bytecode[current_bytecode_pos + 1]
                                  : nullptr;

        // Record DWARF line entry for this instruction. The line map is
        // sorted by bytecode offset (D2: the .dem pipeline backfills every
        // instruction; the .asm pipeline appends per instruction), so the
        // exact match is a binary search.
        if (bytecode_line_map) {
            uint64_t native_pos = encoder.size();
            auto it = std::lower_bound(
                bytecode_line_map->begin(), bytecode_line_map->end(),
                current_bytecode_pos,
                [](const auto& p, uint64_t pos) { return p.first < pos; });
            if (it != bytecode_line_map->end() && it->first == current_bytecode_pos) {
                dwarf_line_entries.push_back({native_pos, it->second});
            }
        }

        // Truncated-instruction guard: a data byte at the image end can be
        // reached when a program lacks HALT before its data region. Translating
        // with null operands would dereference them — stop cleanly instead.
        const bool operands_truncated =
            operands == nullptr &&
            get_instruction_length(opcode_byte, disa_bytecode.data(),
                                   current_bytecode_pos, disa_bytecode.size()) > 1;
        if (operands_truncated) {
            translate_halt();
            break;
        }

        translate_instruction(opcode, operands);

        if (opcode == Opcode::HALT) {
            size_t next_target = disa_bytecode.size();
            for (const auto& target : jump_targets) {
                if (target.first > current_bytecode_pos && target.first < next_target) {
                    next_target = target.first;
                }
            }

            if (next_target < disa_bytecode.size()) {
                current_bytecode_pos = next_target;
                continue;
            }

            break;
        }

        size_t instr_len = get_instruction_length(
            opcode_byte,
            disa_bytecode.data(),
            current_bytecode_pos,
            disa_bytecode.size()
        );
        current_bytecode_pos += instr_len;
    }

    emit_function_epilogue();

    // Shared INT80 runtime, appended after all compiled code. Bytecode
    // execution ends with HALT/RET before this point, so it is reachable
    // only through the call stubs emitted at INT80 sites.
    if (encoder.is_64bit() && int80_used_) {
        encoder.bind_label(int80_runtime_label_);
        emit_int80_runtime();
    }

    // .rodata blob (item 2): appended after all code so LEA_RODATA's
    // RIP-relative targets (code_end + off) resolve here. code_end is the
    // encoder size at this point — before this append.
    if (rodata && !rodata->empty()) {
        uint64_t code_end = encoder.size();
        encoder.emit_raw_bytes(rodata->data(), rodata->size());
        // Patch every LEA_RODATA rel32: rel = (code_end + off) - (site + 4)
        for (const auto& fx : rodata_fixups_) {
            int32_t rel = static_cast<int32_t>(code_end + fx.rodata_offset - (fx.rel32_pos + 4));
            for (int i = 0; i < 4; i++) {
                encoder.patch_byte(fx.rel32_pos + i,
                                   static_cast<uint8_t>((rel >> (i * 8)) & 0xFF));
            }
        }
    }
    rodata_fixups_.clear();

    // Extern library blob (item 3): appended after the .rodata pool. Its
    // internal relocations were resolved against its final VA by the
    // caller (native_compiler), so only call-site rel32 fixups remain:
    // rel = (blob_start + blob_offset) - (site + 4)
    if (!extern_fixups_.empty() || !extern_undefined_.empty()) {
        uint64_t blob_start = encoder.size();
        encoder.emit_raw_bytes(extern_blob_->data(), extern_blob_->size());
        for (const auto& fx : extern_fixups_) {
            int32_t rel = static_cast<int32_t>(blob_start + fx.blob_offset - (fx.rel32_pos + 4));
            for (int i = 0; i < 4; i++) {
                encoder.patch_byte(fx.rel32_pos + i,
                                   static_cast<uint8_t>((rel >> (i * 8)) & 0xFF));
            }
        }
        // Undefined-symbol call sites: record their final image offsets —
        // the ELF emitter resolves them through the PLT.
        for (const auto& ur : extern_undefined_) {
            undefined_sites_.push_back({blob_start + ur.first, ur.second});
        }
    }
    extern_fixups_.clear();

    return encoder.get_code();
}

// --- Instruction translation dispatch ---

void DISAToX86Compiler::translate_instruction(Opcode opcode, const uint8_t* operands) {
    switch (opcode) {
        case Opcode::NOP:   translate_nop(); break;
        case Opcode::HALT:  translate_halt(); break;

        // Arithmetic
        case Opcode::LOAD_IMM:
            // operands is validated before dispatch; operands[0] is always valid here
            translate_load_imm(operands[0], operands ? static_cast<uint64_t>(read_imm32(operands + 1)) : 0);
            break;
        case Opcode::LOAD_IMM64:
            // operands is validated before dispatch; operands[0] is always valid here
            translate_load_imm(operands[0], operands ? read_imm64_ptr(operands + 1) : 0);
            break;
        case Opcode::ADD:   translate_add(operands[0], operands[1]); break;
        case Opcode::SUB:   translate_sub(operands[0], operands[1]); break;
        case Opcode::MOV:   translate_mov(operands[0], operands[1]); break;
        case Opcode::CMP:   translate_cmp(operands[0], operands[1]); break;
        case Opcode::INC:   translate_inc(operands[0]); break;
        case Opcode::DEC:   translate_dec(operands[0]); break;
        case Opcode::NOT:   translate_not(operands[0]); break;
        case Opcode::MUL:   translate_mul(operands[0], operands[1]); break;
        case Opcode::DIV:   translate_div(operands[0], operands[1], true); break;
        case Opcode::MOD:   translate_mod(operands[0], operands[1], true); break;

        // Logic
        case Opcode::AND:   translate_and(operands[0], operands[1]); break;
        case Opcode::OR:    translate_or(operands[0], operands[1]); break;
        case Opcode::XOR:   translate_xor(operands[0], operands[1]); break;
        case Opcode::SHL:   translate_shl(operands[0], operands[1]); break;
        case Opcode::SHR:   translate_shr(operands[0], operands[1]); break;

        // 64-bit variants
        case Opcode::ADD64: translate_add(operands[0], operands[1]); break;
        case Opcode::SUB64: translate_sub(operands[0], operands[1]); break;
        case Opcode::MOV64: translate_mov(operands[0], operands[1]); break;
        case Opcode::CMP64: translate_cmp(operands[0], operands[1]); break;
        case Opcode::AND64: translate_and(operands[0], operands[1]); break;
        case Opcode::OR64:  translate_or(operands[0], operands[1]); break;
        case Opcode::XOR64: translate_xor(operands[0], operands[1]); break;
        case Opcode::INC64: translate_inc(operands[0]); break;
        case Opcode::DEC64: translate_dec(operands[0]); break;
        case Opcode::NOT64: translate_not(operands[0]); break;
        case Opcode::SHL64: translate_shl(operands[0], operands[1]); break;
        case Opcode::SHR64: translate_shr(operands[0], operands[1]); break;
        case Opcode::MUL64: translate_mul(operands[0], operands[2]); break;
        case Opcode::DIV64: translate_div(operands[1], operands[2]); break;
        case Opcode::MOD64: translate_mod(operands[0], operands[2]); break;

        // Extended register ops
        case Opcode::MOVEX: translate_mov(operands[0], operands[1]); break;
        case Opcode::ADDEX: translate_add(operands[0], operands[1]); break;
        case Opcode::SUBEX: translate_sub(operands[0], operands[1]); break;
        case Opcode::MULEX: translate_mul(operands[0], operands[1]); break;
        case Opcode::DIVEX: translate_div(operands[0], operands[1]); break;
        case Opcode::CMPEX: translate_cmp(operands[0], operands[1]); break;
        case Opcode::PUSHEX: translate_push(operands[0]); break;
        case Opcode::POPEX:  translate_pop(operands[0]); break;

        // Control flow
        case Opcode::JMP:  translate_jmp(operands ? read_imm32(operands) : 0); break;
        case Opcode::JZ:   translate_jz(operands ? read_imm32(operands) : 0); break;
        case Opcode::JNZ:  translate_jnz(operands ? read_imm32(operands) : 0); break;
        case Opcode::JS:   translate_js(operands ? read_imm32(operands) : 0); break;
        case Opcode::JNS:  translate_jns(operands ? read_imm32(operands) : 0); break;
        case Opcode::JC:   translate_jc(operands ? read_imm32(operands) : 0); break;
        case Opcode::JNC:  translate_jnc(operands ? read_imm32(operands) : 0); break;
        case Opcode::JO:   translate_jo(operands ? read_imm32(operands) : 0); break;
        case Opcode::JNO:  translate_jno(operands ? read_imm32(operands) : 0); break;
        case Opcode::JG:   translate_jg(operands ? read_imm32(operands) : 0); break;
        case Opcode::JL:   translate_jl(operands ? read_imm32(operands) : 0); break;
        case Opcode::JGE:  translate_jge(operands ? read_imm32(operands) : 0); break;
        case Opcode::JLE:  translate_jle(operands ? read_imm32(operands) : 0); break;
        case Opcode::CALL: translate_call(operands ? read_imm32(operands) : 0); break;
        case Opcode::RET:  translate_ret(); break;

        // Exception family (0x42 sub-ops). VM-mode implements full unwind;
        // native v1 implements THROW as a graceful trap (write + exit) and
        // TRY_PUSH/TRY_POP/GETOBJ as no-ops/passthroughs — code compiled
        // with try/catch runs on the VM target today (documented limit).
        case Opcode::DEBUG: translate_exception_family(); break;

        // Stack operations
        case Opcode::PUSH: translate_push(operands[0]); break;
        case Opcode::POP:  translate_pop(operands[0]); break;
        case Opcode::PUSH_ARG: translate_push_arg(); break;
        case Opcode::POP_ARG:  translate_pop_arg(); break;
        case Opcode::PUSH_FLAG: translate_push_flag(); break;
        case Opcode::POP_FLAG:  translate_pop_flag(); break;

        // Memory operations
        case Opcode::LOAD:   translate_load(operands[0], 0, operands ? static_cast<int32_t>(read_imm32(operands + 1)) : 0); break;
        case Opcode::STORE:  translate_store_imm(operands[0], operands + 1); break;
        case Opcode::LOADR:  translate_loadr(operands[0], operands[1]); break;
        case Opcode::STORER: translate_storer(operands[0], operands[1]); break;
        case Opcode::LEA:    translate_lea(operands[0], operands ? read_imm32(operands + 1) : 0); break;
        case Opcode::LEA_RODATA: translate_lea_rodata(operands[0], operands ? read_imm32(operands + 1) : 0); break;
        case Opcode::WIDE: wide_pending_ = true; break;
        case Opcode::SWAP:   translate_swap(operands[0], operands ? read_imm32(operands + 1) : 0); break;

        // Load/Store extended
        case Opcode::LOADEX:
            // LOADEX reg, imm64-addr: the VM handler loads 8 bytes
            // (loadex.cpp), so force the wide form. The VM image the
            // prologue mmaps is 1 MiB, keeping every valid address in
            // disp32 range.
            translate_load(operands[0], 0,
                           operands ? static_cast<int32_t>(read_imm64_ptr(operands + 1)) : 0, true);
            break;
        case Opcode::STOREX:
            // STOREX reg, imm64-addr: 8-byte store (storex.cpp).
            translate_store_imm(operands[0], operands + 1, true);
            break;

        // I/O operations
        case Opcode::IN:
            translate_in(operands[0], operands[1]);
            break;
        case Opcode::OUT:
            translate_out(operands[0], operands[1]);
            break;
        case Opcode::INB:
            translate_inb(operands[0], operands[1]);
            break;
        case Opcode::OUTB:
            translate_outb(operands[0], operands[1]);
            break;
        case Opcode::INW:
            translate_inw(operands[0], operands[1]);
            break;
        case Opcode::OUTW:
            translate_outw(operands[0], operands[1]);
            break;
        case Opcode::INL:
            translate_inl(operands[0], operands[1]);
            break;
        case Opcode::OUTL:
            translate_outl(operands[0], operands[1]);
            break;
        case Opcode::INSTR:
            translate_instr(operands[0], operands[1]);
            break;
        case Opcode::OUTSTR:
            translate_outstr(operands[0], operands[1]);
            break;

        // DB — data definition, no code emitted (skipped by instruction length)
        case Opcode::DB:
            break;
        case Opcode::INT:
            translate_int80();
            break;

        // Mode control — no-op in native compilation (already x86-64)
        case Opcode::MODE32:
        case Opcode::MODE64:
            break;

        // SIMD - delegate to runtime
        case Opcode::MOVAPS:
        case Opcode::MOVUPS:
        case Opcode::ADDPS:
        case Opcode::SUBPS:
        case Opcode::MULPS:
        case Opcode::DIVPS:
        case Opcode::SQRTPS:
        case Opcode::MAXPS:
        case Opcode::MINPS:
        case Opcode::ANDPS:
        case Opcode::ORPS:
        case Opcode::XORPS:
        case Opcode::CMPPS:
        case Opcode::MOVAPD:
        case Opcode::MOVUPD:
        case Opcode::ADDPD:
        case Opcode::SUBPD:
        case Opcode::MULPD:
        case Opcode::DIVPD:
        case Opcode::SQRTPD:
        case Opcode::MAXPD:
        case Opcode::MINPD:
        case Opcode::ANDPD:
        case Opcode::ORPD:
        case Opcode::XORPD:
        case Opcode::CMPPD:
            emit_runtime_fallback("unimplemented_simd");
            break;

        // AVX - delegate to runtime
        case Opcode::VADDPS:
        case Opcode::VSUBPS:
        case Opcode::VMULPS:
        case Opcode::VDIVPS:
        case Opcode::VSQRTPS:
        case Opcode::VMAXPS:
        case Opcode::VMINPS:
        case Opcode::VANDPS:
        case Opcode::VORPS:
        case Opcode::VXORPS:
        case Opcode::VADDPD:
        case Opcode::VSUBPD:
        case Opcode::VMULPD:
        case Opcode::VDIVPD:
        case Opcode::VSQRTPD:
        case Opcode::VMINPD:
        case Opcode::VANDPD:
        case Opcode::VORPD:
        case Opcode::VXORPD:
        case Opcode::VADD:
        case Opcode::VMUL:
        case Opcode::VDOT:
        case Opcode::VMAX:
        case Opcode::VBROADCAST:
        case Opcode::VCMPGT:
        case Opcode::PACKB:
        case Opcode::UNPACKB:
            emit_runtime_fallback("unimplemented_avx");
            break;

        // FPU - delegate to runtime
        case Opcode::FLD:
            translate_fld(operands);
            break;
        case Opcode::FST:
            translate_fst(operands, false);
            break;
        case Opcode::FSTP:
            translate_fst(operands, true);
            break;
        case Opcode::FILD:
            translate_fild(operands);
            break;
        case Opcode::FIST:
            translate_fist(operands, false);
            break;
        case Opcode::FISTP:
            translate_fist(operands, true);
            break;
        case Opcode::FADD:
            translate_fadd(operands);
            break;
        case Opcode::FSUB:
            translate_fsub(operands);
            break;
        case Opcode::FMUL:
            translate_fmul(operands);
            break;
        case Opcode::FDIV:
            translate_fdiv(operands);
            break;
        case Opcode::FINIT:
            translate_finit();
            break;
        case Opcode::FCLEX:
            translate_fclex();
            break;
        case Opcode::FSTCW:
            translate_fstcw(operands);
            break;
        case Opcode::FLDCW:
            translate_fldcw(operands);
            break;
        case Opcode::FSTSW:
            translate_fstsw(operands);
            break;
        case Opcode::FSIN:
            translate_fpu_unary(0xD9, 0xFE);
            break;
        case Opcode::FCOS:
            translate_fpu_unary(0xD9, 0xFF);
            break;
        case Opcode::FTAN:
            translate_ftan();
            break;
        case Opcode::FSQRT:
            translate_fpu_unary(0xD9, 0xFA);
            break;
        case Opcode::FABS:
            translate_fpu_unary(0xD9, 0xE1);
            break;
        case Opcode::FCHS:
            translate_fpu_unary(0xD9, 0xE0);
            break;
        case Opcode::FCOMPP:
            translate_fcompp(false);
            break;
        case Opcode::FUCOMPP:
            translate_fcompp(true);
            break;

        // MMX - delegate to runtime
        case Opcode::MOVQ:
        case Opcode::PADDB:
        case Opcode::PADDW:
        case Opcode::PADDD:
        case Opcode::PSUBB:
        case Opcode::PSUBW:
        case Opcode::PSUBD:
        case Opcode::PCMPEQB:
        case Opcode::PCMPEQW:
        case Opcode::PCMPEQD:
        case Opcode::EMMS:
            emit_runtime_fallback("unimplemented_mmx");
            break;

        default:
            emit_runtime_fallback("unimplemented_opcode");
            break;
    }
}

// --- Prologue / Epilogue ---

// Callee-side frame, emitted at each CALL target label:
//   [return address]          ← pushed by the CALL (at rbp+8 after push rbp)
//   [old RBP]                 ← push rbp; rbp points here
//   [12 saved registers]      ← reverse of emit_function_epilogue pops
//   [working frame]           ← SPILL_FRAME_SIZE
void DISAToX86Compiler::emit_callee_prologue() {
    encoder.emit_push_reg(X86Register::RBP);
    encoder.emit_mov_reg_reg(X86Register::RBP, X86Register::RSP);
    // SysV: rdi/rsi/rdx/rcx carry the first four arguments. RSI doubles as
    // the VM memory base: the caller saved it at [rbp+16] (just above the
    // return address) for the duration of the call, so re-establish the
    // base from there after importing the args. rax/rdx/rcx are also
    // caller-clobbered and get saved via the register pushes below.
    // The remaining R4-R7 slots stay invalid — SysV puts further args on
    // the stack and the VM model only fills R0-R3 from .dem calls today.
    if (encoder.is_64bit()) {
        encoder.emit_mov_mem_reg(X86Register::RBP, arg_slot_offset(0), X86Register::RDI);
        slot_contains_valid[0] = true;
        encoder.emit_mov_mem_reg(X86Register::RBP, arg_slot_offset(1), X86Register::RSI);
        slot_contains_valid[1] = true;
        encoder.emit_mov_mem_reg(X86Register::RBP, arg_slot_offset(2), X86Register::RDX);
        slot_contains_valid[2] = true;
        encoder.emit_mov_mem_reg(X86Register::RBP, arg_slot_offset(3), X86Register::RCX);
        slot_contains_valid[3] = true;
        encoder.emit_mov_reg_mem(X86Register::RSI, X86Register::RBP, 24); // VM base
        // ([rbp+8]=retaddr, [rbp+16]=8-byte pad, [rbp+24]=saved base —
        // the caller pushes the base, then pads 8 before the call)
        // VM SP/FP hand-off: the caller parked its R4/R5 in VM memory just
        // before the call (SysV arguments only carry R0-R3, but .dem frames
        // build relative to R5 and reserve below R4).
        encoder.emit_mov_reg_mem(X86Register::RAX, X86Register::RSI, VM_SP_SLOT);
        encoder.emit_mov_mem_reg(X86Register::RBP, arg_slot_offset(4), X86Register::RAX);
        encoder.emit_mov_reg_mem(X86Register::RAX, X86Register::RSI, VM_FP_SLOT);
        encoder.emit_mov_mem_reg(X86Register::RBP, arg_slot_offset(5), X86Register::RAX);
        slot_contains_valid[4] = true;
        slot_contains_valid[5] = true;
    }
    // SysV-correct save set (minor task): only rbx + r12-r15 are
    // callee-saved. Caller-clobbered registers (rax, rcx, rdx, r8-r11)
    // need no save: the register cache is flushed to slots before any
    // call, and the INT80 runtime preserves the callee-saved set itself.
    encoder.emit_push_reg(X86Register::RBX);
    if (encoder.is_64bit()) {
        encoder.emit_push_reg(X86Register::R12);
        encoder.emit_push_reg(X86Register::R13);
        encoder.emit_push_reg(X86Register::R14);
        encoder.emit_push_reg(X86Register::R15);
    }
    encoder.emit_sub_reg_imm32(X86Register::RSP, SPILL_FRAME_SIZE);
}

void DISAToX86Compiler::emit_function_prologue() {
    encoder.emit_push_reg(X86Register::RBP);
    encoder.emit_mov_reg_reg(X86Register::RBP, X86Register::RSP);

    // SysV-correct save set (minor task): only rbx + r12-r15 are
    // callee-saved. Caller-clobbered registers (rax, rcx, rdx, r8-r11)
    // need no save: the register cache is flushed to slots before any
    // call, and the INT80 runtime preserves the callee-saved set itself.
    encoder.emit_push_reg(X86Register::RBX);
    if (encoder.is_64bit()) {
        encoder.emit_push_reg(X86Register::R12);
        encoder.emit_push_reg(X86Register::R13);
        encoder.emit_push_reg(X86Register::R14);
        encoder.emit_push_reg(X86Register::R15);
        // Entry R4/R5 (VM SP/FP) import: the _start stub seeded the hand-off
        // cells with the top of VM memory; the entry function's frame model
        // builds below them.
        encoder.emit_mov_reg_mem(X86Register::RAX, X86Register::RSI, VM_SP_SLOT);
        encoder.emit_mov_mem_reg(X86Register::RBP, arg_slot_offset(4), X86Register::RAX);
        encoder.emit_mov_reg_mem(X86Register::RAX, X86Register::RSI, VM_FP_SLOT);
        encoder.emit_mov_mem_reg(X86Register::RBP, arg_slot_offset(5), X86Register::RAX);
        slot_contains_valid[4] = true;
        slot_contains_valid[5] = true;
    }

    encoder.emit_sub_reg_imm32(X86Register::RSP, SPILL_FRAME_SIZE);
}

void DISAToX86Compiler::emit_function_epilogue() {
    flush_all_registers();

    // Unwind the frame built by emit_function_prologue (entry) or
    // emit_callee_prologue (called functions):
    //   add rsp, SPILL   → skip the working frame
    //   pop r15..rbx     → restore the SysV callee-saved set
    //   pop rbp          → restore caller's frame pointer
    //   ret              → [rsp] is the return address pushed by CALL
    encoder.emit_add_reg_imm32(X86Register::RSP, SPILL_FRAME_SIZE);

    if (encoder.is_64bit()) {
        encoder.emit_pop_reg(X86Register::R15);
        encoder.emit_pop_reg(X86Register::R14);
        encoder.emit_pop_reg(X86Register::R13);
        encoder.emit_pop_reg(X86Register::R12);
    }
    encoder.emit_pop_reg(X86Register::RBX);

    // SysV return: the return value (VM R0) goes in RAX. Loaded AFTER the
    // register pops — 'pop rax' above would otherwise clobber it. RBP is
    // still valid here (popped below).
    if (encoder.is_64bit()) {
        int32_t r0_off = spill_slots[0];
        encoder.emit_mov_reg_mem(X86Register::RAX, X86Register::RBP, r0_off);
        slot_contains_valid[0] = true;
    }

    encoder.emit_pop_reg(X86Register::RBP);
    encoder.emit_ret();
}

// --- Register management ---

X86Register DISAToX86Compiler::acquire_physical(uint8_t virt_reg) {
    auto it = reg_state_map.find(virt_reg);
    if (it != reg_state_map.end()) {
        reg_alloc.update_lru_custom(virt_reg);
        return it->second.phys;
    }

    X86Register phys = reg_alloc.allocate_register(virt_reg);

    for (auto state_it = reg_state_map.begin(); state_it != reg_state_map.end(); ++state_it) {
        if (state_it->first == virt_reg || state_it->second.phys != phys) {
            continue;
        }

        if (state_it->second.dirty) {
            spill_virtual_value(state_it->first, phys);
        }
        reg_state_map.erase(state_it);
        break;
    }

    reg_state_map[virt_reg] = {phys, false, false};
    return phys;
}

int32_t DISAToX86Compiler::ensure_spill_slot(uint8_t virt_reg) {
    auto it = spill_slots.find(virt_reg);
    if (it != spill_slots.end()) {
        return it->second;
    }

    // VM R0-R7 use the pinned argument-slot offsets so every frame has the
    // same layout for the shared INT80 runtime's frame-chain reads.
    int32_t offset;
    if (virt_reg < 8) {
        offset = arg_slot_offset(virt_reg);
    } else {
        offset = -(MAX_SAVED_REGISTER_BYTES +
                   static_cast<int32_t>(spill_slots.size() + 1) * SPILL_SLOT_SIZE);
    }
    spill_slots[virt_reg] = offset;
    slot_contains_valid[virt_reg] = false;
    return offset;
}

void DISAToX86Compiler::restore_virtual_value(uint8_t virt_reg, X86Register phys) {
    auto spill_it = spill_slots.find(virt_reg);
    auto valid_it = slot_contains_valid.find(virt_reg);
    if (spill_it != spill_slots.end() &&
        valid_it != slot_contains_valid.end() &&
        valid_it->second) {
        encoder.emit_mov_reg_mem(phys, X86Register::RBP, spill_it->second);
        return;
    }

    encoder.emit_xor_reg_reg(phys, phys);
}

void DISAToX86Compiler::spill_virtual_value(uint8_t virt_reg, X86Register phys) {
    int32_t offset = ensure_spill_slot(virt_reg);
    slot_contains_valid[virt_reg] = true;
    encoder.emit_mov_mem_reg(X86Register::RBP, offset, phys);
}

void DISAToX86Compiler::clear_cached_registers() {
    for (const auto& pair : reg_state_map) {
        reg_alloc.free_register(pair.first);
    }
    reg_state_map.clear();
    // Any register reload may pick a different physical register, and any
    // cache flush may change slot contents — cached-constant identities are
    // no longer trustworthy.
    constant_regs_.clear();
    constant_values_.clear();
}

void DISAToX86Compiler::load_register(uint8_t virt_reg, X86Register phys) {
    // Hybrid model: VM R0-R7 (argument/return registers) are NEVER cached —
    // their spill slots are the single source of truth, reloaded on every
    // access and written through on every definition. This keeps INT80
    // emulations (which read the slots) consistent regardless of how many
    // calls or cache evictions happened in between.
    if (virt_reg < 8) {
        // A pending dirty value (e.g. INC RAX just mutated the phys reg)
        // must reach the slot BEFORE anything reloads from it — otherwise
        // the reload observes the pre-operation value.
        auto it = reg_state_map.find(virt_reg);
        if (it != reg_state_map.end() && it->second.dirty) {
            spill_virtual_value(virt_reg, it->second.phys);
            it->second.dirty = false;
        }
        restore_virtual_value(virt_reg, phys);
        return;
    }

    auto it = reg_state_map.find(virt_reg);
    if (it != reg_state_map.end() && it->second.loaded) return;

    restore_virtual_value(virt_reg, phys);
    reg_state_map[virt_reg] = {phys, true, false};
}

void DISAToX86Compiler::store_register(uint8_t virt_reg, X86Register phys) {
    auto it = reg_state_map.find(virt_reg);
    if (it == reg_state_map.end() || !it->second.dirty) return;

    spill_virtual_value(virt_reg, phys);
    it->second.dirty = false;
}

void DISAToX86Compiler::mark_dirty(uint8_t virt_reg) {
    auto it = reg_state_map.find(virt_reg);
    if (it != reg_state_map.end()) {
        it->second.dirty = true;
    }
    // The value is about to change through this register — it is no longer
    // a known constant.
    constant_regs_.erase(virt_reg);
    constant_values_.erase(virt_reg);
}

void DISAToX86Compiler::flush_register(uint8_t virt_reg) {
    auto it = reg_state_map.find(virt_reg);
    if (it == reg_state_map.end()) return;

    if (it->second.dirty) {
        store_register(virt_reg, it->second.phys);
        it->second.dirty = false;
    }
    reg_state_map.erase(it);
    reg_alloc.free_register(virt_reg);
}

void DISAToX86Compiler::flush_all_registers() {
    for (auto& pair : reg_state_map) {
        if (pair.second.dirty) {
            spill_virtual_value(pair.first, pair.second.phys);
            pair.second.dirty = false;
        }
    }
}

X86Register DISAToX86Compiler::get_loaded_physical(uint8_t virt_reg) {
    acquire_physical(virt_reg);
    X86Register phys = reg_state_map[virt_reg].phys;
    load_register(virt_reg, phys);
    return phys;
}

X86Register DISAToX86Compiler::get_writable_physical(uint8_t virt_reg) {
    acquire_physical(virt_reg);
    X86Register phys = reg_state_map[virt_reg].phys;
    load_register(virt_reg, phys);
    mark_dirty(virt_reg);

    // Hybrid model: writes to VM R0-R7 store through to the slot
    // immediately — the slot must always reflect the latest value because
    // INT80 emulations and cross-call argument passing read the slots.
    if (virt_reg < 8) {
        spill_virtual_value(virt_reg, phys);
    }
    return phys;
}

// --- Data section support ---

void DISAToX86Compiler::emit_data_initialization(const std::vector<uint8_t>& bytecode,
                                                   [[maybe_unused]] uint32_t entry_point) {
    // Scan the entire bytecode for non-zero bytes and copy them into the
    // memory buffer at RSI. Memory is zeroed by the _start stub.
    // In 32-bit mode, use 4-byte chunks because emit_mov_reg_imm64
    // only stores 4 bytes of the immediate (no REX.W prefix).
    const size_t chunk_size = encoder.is_64bit() ? 8 : 4;
    size_t pos = 0;
    while (pos < bytecode.size()) {
        if (bytecode[pos] == 0) { pos++; continue; }
        size_t run_start = pos;
        size_t run_end = run_start;
        while (run_end < bytecode.size() && bytecode[run_end] != 0) run_end++;
        // Include one trailing zero byte so null-terminated strings work
        if (run_end < bytecode.size()) run_end++;
        for (size_t chunk_start = run_start; chunk_start < run_end; chunk_start += chunk_size) {
            uint64_t val = 0;
            for (size_t i = 0; i < chunk_size && (chunk_start + i) < run_end; i++)
                val |= static_cast<uint64_t>(bytecode[chunk_start + i]) << (i * 8);
            if (val != 0) {
                encoder.emit_mov_reg_imm64(X86Register::RAX, val);
                encoder.emit_mov_mem_reg(X86Register::RSI, static_cast<int32_t>(chunk_start), X86Register::RAX);
            }
        }
        pos = run_end;
    }
}

// --- I/O instruction translators ---
// Console ports (0x00 stdin/stdout alias, 0x01 console) use Linux syscall
// I/O. Other ports have no native device: writes are ignored and reads
// yield 0, matching the VM DeviceManager's unregistered-port behavior
// (the VM's attached devices — counter, timer, gfx — have no native
// counterpart). After each I/O operation, register cache is invalidated
// so the next instruction re-loads from frame-relative spill slots.

void DISAToX86Compiler::translate_out(uint8_t reg, uint8_t port) {
    if (port != 0x01 && port != 0x00) return;
    flush_all_registers();
    clear_cached_registers();
    
    encoder.emit_push_reg(X86Register::RDI);
    encoder.emit_push_reg(X86Register::RSI);

    restore_virtual_value(reg, X86Register::RAX);
    encoder.emit_push_reg(X86Register::RAX);
    encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::RSP);
    encoder.emit_mov_reg_imm32(X86Register::RDI, 1);
    encoder.emit_mov_reg_imm32(X86Register::RDX, 1);
    encoder.emit_mov_reg_imm32(X86Register::RAX, encoder.is_64bit() ? 1 : 4); // write=1 (x64) or 4 (x86)
    // 32-bit int 0x80 ABI: EBX=fd, ECX=buf, EDX=len
    // Our 64-bit setup: RDI=fd, RSI=buf, RDX=len — swap for 32-bit
    if (!encoder.is_64bit()) {
        encoder.emit_mov_reg_reg(X86Register::RBX, X86Register::RDI);  // fd
        encoder.emit_mov_reg_reg(X86Register::RCX, X86Register::RSI);  // buf
    }
    encoder.emit_syscall();
    encoder.emit_add_reg_imm32(X86Register::RSP, 8);
    encoder.emit_pop_reg(X86Register::RSI);
    encoder.emit_pop_reg(X86Register::RDI);

    clear_cached_registers();
}

void DISAToX86Compiler::translate_outb(uint8_t reg, uint8_t port) {
    translate_out(reg, port);
}

void DISAToX86Compiler::translate_outw(uint8_t reg, uint8_t port) {
    if (port != 0x01 && port != 0x00) return;
    flush_all_registers();
    clear_cached_registers();

    encoder.emit_push_reg(X86Register::RSI);
    restore_virtual_value(reg, X86Register::RAX);
    encoder.emit_push_reg(X86Register::RAX);
    encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::RSP);
    encoder.emit_mov_reg_imm32(X86Register::RDI, 1);
    encoder.emit_mov_reg_imm32(X86Register::RDX, 2);
    encoder.emit_mov_reg_imm32(X86Register::RAX, encoder.is_64bit() ? 1 : 4); // write (1 x64, 4 x86)
    if (!encoder.is_64bit()) {
        encoder.emit_mov_reg_reg(X86Register::RBX, X86Register::RDI);  // fd
        encoder.emit_mov_reg_reg(X86Register::RCX, X86Register::RSI);  // buf
    }
    encoder.emit_syscall();
    encoder.emit_add_reg_imm32(X86Register::RSP, 8);
    encoder.emit_pop_reg(X86Register::RSI);
}

void DISAToX86Compiler::translate_outl(uint8_t reg, uint8_t port) {
    if (port != 0x01 && port != 0x00) return;
    flush_all_registers();
    clear_cached_registers();

    encoder.emit_push_reg(X86Register::RSI);
    restore_virtual_value(reg, X86Register::RAX);
    encoder.emit_push_reg(X86Register::RAX);
    encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::RSP);
    encoder.emit_mov_reg_imm32(X86Register::RDI, 1);
    encoder.emit_mov_reg_imm32(X86Register::RDX, 4);
    encoder.emit_mov_reg_imm32(X86Register::RAX, encoder.is_64bit() ? 1 : 4); // write (1 x64, 4 x86)
    if (!encoder.is_64bit()) {
        encoder.emit_mov_reg_reg(X86Register::RBX, X86Register::RDI);  // fd
        encoder.emit_mov_reg_reg(X86Register::RCX, X86Register::RSI);  // buf
    }
    encoder.emit_syscall();
    encoder.emit_add_reg_imm32(X86Register::RSP, 8);
    encoder.emit_pop_reg(X86Register::RSI);
}

void DISAToX86Compiler::translate_outstr(uint8_t reg, uint8_t port) {
    if (port != 0x01 && port != 0x00) return;
    flush_all_registers();
    
    // Save scratch registers around the strlen/write sequence.
    encoder.emit_push_reg(X86Register::RDI);
    encoder.emit_push_reg(X86Register::RSI);
    
    // In 32-bit mode, use EBX as scratch to avoid R8→EAX aliasing.
    // EBX is callee-saved and safe to clobber here.
    X86Register scratch = encoder.is_64bit() ? X86Register::R8 : X86Register::RBX;
    
    // Get string address from reg_state_map into scratch. The address is
    // EITHER a VM offset (RSI-relative, from sys.alloc/array paths) OR an
    // absolute .rodata pointer (LEA_RODATA, values beyond the 64 KiB VM
    // memory window). Distinguish at runtime: VM offsets are < 0x10000,
    // image pointers are >= 0x400000.
    auto it_s = reg_state_map.find(reg);
    if (it_s != reg_state_map.end() && it_s->second.loaded) {
        encoder.emit_mov_reg_reg(scratch, it_s->second.phys);
    } else {
        restore_virtual_value(reg, scratch);
    }
    if (encoder.is_64bit()) {
        auto vm_path = encoder.create_label();
        auto done_path = encoder.create_label();
        encoder.emit_cmp_reg_imm32(scratch, 0x10000);
        encoder.emit_jnc_label(vm_path);     // >= 0x10000 → absolute pointer
        encoder.emit_add_reg_reg(scratch, X86Register::RSI);
        encoder.bind_label(vm_path);
        encoder.bind_label(done_path);
    } else {
        encoder.emit_add_reg_reg(scratch, X86Register::RSI);
    }
    
    // strlen: scan for null at [scratch]
    encoder.emit_mov_reg_reg(X86Register::RDI, scratch);
    encoder.emit_mov_reg_imm32(X86Register::RCX, 256);
    encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX);
    encoder.emit_cld();
    encoder.emit_repne_scasb();
    
    // length = (rdi - 1) - scratch
    encoder.emit_mov_reg_reg(X86Register::RDX, X86Register::RDI);
    encoder.emit_dec_reg(X86Register::RDX);
    encoder.emit_sub_reg_reg(X86Register::RDX, scratch);
    
    // write(1, scratch, len)
    encoder.emit_mov_reg_reg(X86Register::RSI, scratch);
    encoder.emit_mov_reg_imm32(X86Register::RDI, 1);
    encoder.emit_mov_reg_imm32(X86Register::RAX, encoder.is_64bit() ? 1 : 4); // write (1 x64, 4 x86)
    if (!encoder.is_64bit()) {
        encoder.emit_mov_reg_reg(X86Register::RBX, X86Register::RDI);  // fd
        encoder.emit_mov_reg_reg(X86Register::RCX, X86Register::RSI);  // buf
    }
    encoder.emit_syscall();
    
    // Restore RSI and RDI
    encoder.emit_pop_reg(X86Register::RSI);
    encoder.emit_pop_reg(X86Register::RDI);
    
    clear_cached_registers();
}

void DISAToX86Compiler::begin_fpu_sequence() {
    flush_all_registers();
    clear_cached_registers();
}

void DISAToX86Compiler::finish_fpu_sequence() {
    clear_cached_registers();
}

void DISAToX86Compiler::emit_x87_mem_op(uint8_t opcode, uint8_t reg_opcode) {
    encoder.emit_raw_byte(opcode);
    encoder.emit_raw_byte(static_cast<uint8_t>((reg_opcode & 0x7) << 3));
}

// Truncation bracket for FIST/FISTP: FSTCW the guest's control word to
// [rsp], park a copy with RC=10b (truncate) at [rsp+2], activate it,
// and (exit) restore the original. [rsp]+8 slot; SIB addressing keeps
// the bytes REX-free, so 32- and 64-bit modes share the encoding.
void DISAToX86Compiler::emit_x87_truncation_enter() {
    encoder.emit_sub_reg_imm32(X86Register::RSP, 8);
    encoder.emit_raw_byte(0xD9); encoder.emit_raw_byte(0x3C);
    encoder.emit_raw_byte(0x24);                          // FSTCW [rsp] (D9 /7)
    encoder.emit_raw_byte(0x66); encoder.emit_raw_byte(0x8B);
    encoder.emit_raw_byte(0x04); encoder.emit_raw_byte(0x24);  // mov ax, [rsp]
    encoder.emit_raw_byte(0x66); encoder.emit_raw_byte(0x0D);
    encoder.emit_raw_byte(0x00); encoder.emit_raw_byte(0x0C);  // or ax, 0x0C00
    encoder.emit_raw_byte(0x66); encoder.emit_raw_byte(0x89);
    encoder.emit_raw_byte(0x44); encoder.emit_raw_byte(0x24);
    encoder.emit_raw_byte(0x02);                          // mov [rsp+2], ax
    encoder.emit_raw_byte(0xD9); encoder.emit_raw_byte(0x6C);
    encoder.emit_raw_byte(0x24); encoder.emit_raw_byte(0x02);  // FLDCW [rsp+2]
}

void DISAToX86Compiler::emit_x87_truncation_exit() {
    encoder.emit_raw_byte(0xD9); encoder.emit_raw_byte(0x2C);
    encoder.emit_raw_byte(0x24);                          // FLDCW [rsp]
    encoder.emit_add_reg_imm32(X86Register::RSP, 8);
}

void DISAToX86Compiler::emit_vmaddr_in_rax(uint32_t vm_addr) {
    encoder.emit_mov_reg_imm32(X86Register::RAX, static_cast<int32_t>(vm_addr));
    encoder.emit_add_reg_reg(X86Register::RAX, X86Register::RSI);
}

void DISAToX86Compiler::emit_fpu_immediate_double(uint64_t raw_double, uint8_t opcode, uint8_t reg_opcode) {
    encoder.emit_mov_reg_imm64(X86Register::RAX, raw_double);
    encoder.emit_push_reg(X86Register::RAX);
    encoder.emit_mov_reg_reg(X86Register::RAX, X86Register::RSP);
    emit_x87_mem_op(opcode, reg_opcode);
    encoder.emit_add_reg_imm32(X86Register::RSP, 8);
}

void DISAToX86Compiler::emit_fpu_immediate_int32(int32_t value, uint8_t opcode, uint8_t reg_opcode) {
    encoder.emit_mov_reg_imm32(X86Register::RAX, value);
    encoder.emit_push_reg(X86Register::RAX);
    encoder.emit_mov_reg_reg(X86Register::RAX, X86Register::RSP);
    emit_x87_mem_op(opcode, reg_opcode);
    encoder.emit_add_reg_imm32(X86Register::RSP, 8);
}

void DISAToX86Compiler::emit_x87_raw_op(uint8_t opcode1, uint8_t opcode2) {
    encoder.emit_raw_byte(opcode1);
    encoder.emit_raw_byte(opcode2);
}

void DISAToX86Compiler::emit_fpu_compare_flags() {
    auto skip_less = encoder.create_label();

    encoder.emit_raw_byte(0xDF);
    encoder.emit_raw_byte(0xE0);  // FNSTSW AX

    encoder.emit_mov_reg_reg(X86Register::RDX, X86Register::RAX);
    encoder.emit_and_reg_imm32(X86Register::RAX, 0x4100);  // Preserve C0->CF and C3->ZF in AH
    encoder.emit_and_reg_imm32(X86Register::RDX, 0x4500);  // Extract C0/C2/C3 from status word
    encoder.emit_cmp_reg_imm32(X86Register::RDX, 0x0100);  // Less-than is the ordered C0-only case
    encoder.emit_jnz_label(skip_less);
    encoder.emit_or_reg_imm32(X86Register::RAX, 0x8000);   // Map less-than onto SF for VM JL/JLE rules
    encoder.bind_label(skip_less);

    encoder.emit_xor_reg_reg(X86Register::R11, X86Register::R11); // Clear OF before SAHF
    encoder.emit_raw_byte(0x9E);  // SAHF
}

void DISAToX86Compiler::translate_fld(const uint8_t* operands) {
    begin_fpu_sequence();

    uint8_t operand_type = operands ? operands[0] : 0xFF;
    if (operand_type == 0x01) {
        emit_vmaddr_in_rax(read_imm32(operands + 1));
        emit_x87_mem_op(0xDD, 0);  // FLD m64fp
    } else if (operand_type == 0x02) {
        emit_fpu_immediate_double(read_imm64_ptr(operands + 1), 0xDD, 0);
    } else {
        emit_runtime_fallback("unsupported_fld_operand");
        return;
    }

    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_fst(const uint8_t* operands, bool pop_after_store) {
    begin_fpu_sequence();

    uint8_t operand_type = operands ? operands[0] : 0xFF;
    if (operand_type == 0x01) {
        emit_vmaddr_in_rax(read_imm32(operands + 1));
        emit_x87_mem_op(0xDD, pop_after_store ? 3 : 2);  // FST/FSTP m64fp
    } else {
        emit_runtime_fallback("unsupported_fst_operand");
        return;
    }

    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_fild(const uint8_t* operands) {
    begin_fpu_sequence();

    uint8_t operand_type = operands ? operands[0] : 0xFF;
    if (operand_type == 0x00) {
        emit_fpu_immediate_int32(static_cast<int32_t>(read_imm32(operands + 1)), 0xDB, 0); // FILD m32int
    } else if (operand_type == 0x01) {
        emit_vmaddr_in_rax(read_imm32(operands + 1));
        emit_x87_mem_op(0xDB, 0);  // FILD m32int
    } else {
        emit_runtime_fallback("unsupported_fild_operand");
        return;
    }

    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_fist(const uint8_t* operands, bool pop_after_store) {
    begin_fpu_sequence();

    uint8_t operand_type = operands ? operands[0] : 0xFF;
    if (operand_type == 0x01) {
        // The VM converts with static_cast (C truncation semantics); the
        // x87 control word defaults to round-to-nearest, so a bare FISTP
        // diverges on every .5 fraction. Switch RC to truncate around the
        // store, then restore whatever the guest had programmed (FLDCW
        // may have set a custom word). The assembler only emits the
        // int32 form (0x01); the VM's int16/int64 forms (0x02/0x03) are
        // bytecode-only and stay unsupported here.
        emit_x87_truncation_enter();
        emit_vmaddr_in_rax(read_imm32(operands + 1));
        emit_x87_mem_op(0xDB, pop_after_store ? 3 : 2);  // FIST/FISTP m32int
        emit_x87_truncation_exit();
    } else {
        emit_runtime_fallback("unsupported_fist_operand");
        return;
    }

    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_fadd(const uint8_t* operands) {
    begin_fpu_sequence();
    uint8_t operand_type = operands ? operands[0] : 0xFF;
    if (operand_type == 0x01) {
        emit_vmaddr_in_rax(read_imm32(operands + 1));
        emit_x87_mem_op(0xDC, 0);  // FADD m64fp
    } else if (operand_type == 0x02) {
        emit_fpu_immediate_double(read_imm64_ptr(operands + 1), 0xDC, 0);
    } else {
        emit_runtime_fallback("unsupported_fadd_operand");
        return;
    }
    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_fsub(const uint8_t* operands) {
    begin_fpu_sequence();
    uint8_t operand_type = operands ? operands[0] : 0xFF;
    if (operand_type == 0x01) {
        emit_vmaddr_in_rax(read_imm32(operands + 1));
        emit_x87_mem_op(0xDC, 4);  // FSUB m64fp
    } else if (operand_type == 0x02) {
        emit_fpu_immediate_double(read_imm64_ptr(operands + 1), 0xDC, 4);
    } else {
        emit_runtime_fallback("unsupported_fsub_operand");
        return;
    }
    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_fmul(const uint8_t* operands) {
    begin_fpu_sequence();
    uint8_t operand_type = operands ? operands[0] : 0xFF;
    if (operand_type == 0x01) {
        emit_vmaddr_in_rax(read_imm32(operands + 1));
        emit_x87_mem_op(0xDC, 1);  // FMUL m64fp
    } else if (operand_type == 0x02) {
        emit_fpu_immediate_double(read_imm64_ptr(operands + 1), 0xDC, 1);
    } else {
        emit_runtime_fallback("unsupported_fmul_operand");
        return;
    }
    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_fdiv(const uint8_t* operands) {
    begin_fpu_sequence();
    uint8_t operand_type = operands ? operands[0] : 0xFF;
    if (operand_type == 0x01) {
        emit_vmaddr_in_rax(read_imm32(operands + 1));
        emit_x87_mem_op(0xDC, 6);  // FDIV m64fp
    } else if (operand_type == 0x02) {
        emit_fpu_immediate_double(read_imm64_ptr(operands + 1), 0xDC, 6);
    } else {
        emit_runtime_fallback("unsupported_fdiv_operand");
        return;
    }
    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_finit() {
    begin_fpu_sequence();
    encoder.emit_raw_byte(0xDB);
    encoder.emit_raw_byte(0xE3);  // FNINIT
    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_fclex() {
    begin_fpu_sequence();
    encoder.emit_raw_byte(0xDB);
    encoder.emit_raw_byte(0xE2);  // FNCLEX
    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_fstcw(const uint8_t* operands) {
    begin_fpu_sequence();
    emit_vmaddr_in_rax(read_imm32(operands));
    emit_x87_mem_op(0xD9, 7);  // FNSTCW m2byte
    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_fldcw(const uint8_t* operands) {
    begin_fpu_sequence();
    emit_vmaddr_in_rax(read_imm32(operands));
    emit_x87_mem_op(0xD9, 5);  // FLDCW m2byte
    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_fstsw(const uint8_t* operands) {
    begin_fpu_sequence();
    uint8_t operand_type = operands ? operands[0] : 0xFF;
    if (operand_type == 0x00) {
        emit_vmaddr_in_rax(read_imm32(operands + 1));
        emit_x87_mem_op(0xDD, 7);  // FNSTSW m2byte
    } else if (operand_type == 0x01) {
        encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX);
        encoder.emit_raw_byte(0xDF);
        encoder.emit_raw_byte(0xE0);  // FNSTSW AX
        spill_virtual_value(0, X86Register::RAX);
    } else {
        emit_runtime_fallback("unsupported_fstsw_operand");
        return;
    }
    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_fpu_unary(uint8_t opcode1, uint8_t opcode2) {
    begin_fpu_sequence();
    emit_x87_raw_op(opcode1, opcode2);
    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_ftan() {
    begin_fpu_sequence();
    emit_x87_raw_op(0xD9, 0xF2);  // FPTAN
    emit_x87_raw_op(0xDD, 0xD8);  // FSTP ST(0): discard the helper 1.0 push
    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_fcompp(bool unordered_compare) {
    begin_fpu_sequence();
    if (unordered_compare) {
        emit_x87_raw_op(0xDA, 0xE9);  // FUCOMPP
    } else {
        emit_x87_raw_op(0xDE, 0xD9);  // FCOMPP
    }
    emit_fpu_compare_flags();
    finish_fpu_sequence();
}

void DISAToX86Compiler::translate_in(uint8_t reg, uint8_t port) {
    if (port != 0x01 && port != 0x00) {
        // Unattached port: the VM DeviceManager returns 0 for reads.
        flush_all_registers();
        clear_cached_registers();
        encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX);
        spill_virtual_value(reg, X86Register::RAX);
        return;
    }
    flush_all_registers();
    clear_cached_registers();

    // read(0, &temp, 1); spill zero-extended byte into the canonical stack slot
    encoder.emit_push_reg(X86Register::RDI);
    encoder.emit_push_reg(X86Register::RSI);
    encoder.emit_sub_reg_imm32(X86Register::RSP, 8);  // allocate temp

    encoder.emit_xor_reg_reg(X86Register::RDI, X86Register::RDI);  // stdin
    encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::RSP);  // buf = temp
    encoder.emit_mov_reg_imm32(X86Register::RDX, 1);
    encoder.emit_mov_reg_imm32(X86Register::RAX, encoder.is_64bit() ? 0 : 3);  // sys_read
    if (!encoder.is_64bit()) {
        encoder.emit_mov_reg_reg(X86Register::RBX, X86Register::RDI);  // fd
        encoder.emit_mov_reg_reg(X86Register::RCX, X86Register::RSI);  // buf
    }
    encoder.emit_syscall();

    // Zero-extend byte into RAX
    encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX);
    // mov al, byte [rsp]
    encoder.emit_raw_byte(0x8A);
    encoder.emit_raw_byte(0x04);
    encoder.emit_raw_byte(0x24);

    spill_virtual_value(reg, X86Register::RAX);

    // Clean up: add rsp, 8 (remove temp), pop rsi, pop rdi
    encoder.emit_add_reg_imm32(X86Register::RSP, 8);
    encoder.emit_pop_reg(X86Register::RSI);
    encoder.emit_pop_reg(X86Register::RDI);
}

void DISAToX86Compiler::translate_inb(uint8_t reg, uint8_t port) {
    translate_in(reg, port);
}

void DISAToX86Compiler::translate_inw(uint8_t reg, uint8_t port) {
    if (port != 0x01 && port != 0x00) {
        // Unattached port: zeros into the byte-split register pair.
        flush_all_registers();
        clear_cached_registers();
        encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX);
        spill_virtual_value(reg, X86Register::RAX);
        if (static_cast<size_t>(reg + 1) < 134) {
            spill_virtual_value(static_cast<uint8_t>(reg + 1), X86Register::RAX);
        }
        return;
    }
    flush_all_registers();
    clear_cached_registers();

    // read(0, &temp, 2); spill temp[0] and temp[1] into consecutive virtual registers
    encoder.emit_push_reg(X86Register::RDI);
    encoder.emit_push_reg(X86Register::RSI);
    encoder.emit_sub_reg_imm32(X86Register::RSP, 8);

    encoder.emit_xor_reg_reg(X86Register::RDI, X86Register::RDI);
    encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::RSP);
    encoder.emit_mov_reg_imm32(X86Register::RDX, 2);
    encoder.emit_mov_reg_imm32(X86Register::RAX, encoder.is_64bit() ? 0 : 3);  // sys_read
    if (!encoder.is_64bit()) {
        encoder.emit_mov_reg_reg(X86Register::RBX, X86Register::RDI);  // fd
        encoder.emit_mov_reg_reg(X86Register::RCX, X86Register::RSI);  // buf
    }
    encoder.emit_syscall();

    // Load byte 0 - [RSP+0]=temp, [RSP+8]=RSI, [RSP+16]=RDI
    encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX);
    encoder.emit_raw_byte(0x8A);
    encoder.emit_raw_byte(0x04);
    encoder.emit_raw_byte(0x24);
    spill_virtual_value(reg, X86Register::RAX);

    // Load byte 1
    if (static_cast<size_t>(reg + 1) < 134) {
        encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX);
        encoder.emit_raw_byte(0x8A);
        encoder.emit_raw_byte(0x44);
        encoder.emit_raw_byte(0x24);
        encoder.emit_raw_byte(0x01);
        spill_virtual_value(reg + 1, X86Register::RAX);
    }

    encoder.emit_add_reg_imm32(X86Register::RSP, 8);
    encoder.emit_pop_reg(X86Register::RSI);
    encoder.emit_pop_reg(X86Register::RDI);
}

void DISAToX86Compiler::translate_inl(uint8_t reg, uint8_t port) {
    if (port != 0x01 && port != 0x00) {
        // Unattached port: zeros into the byte-split register quad.
        flush_all_registers();
        clear_cached_registers();
        encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX);
        for (size_t i = 0; i < 4 && (reg + i) < 134; i++) {
            spill_virtual_value(static_cast<uint8_t>(reg + i), X86Register::RAX);
        }
        return;
    }
    flush_all_registers();
    clear_cached_registers();

    // read(0, &temp, 4); spill temp[0..3] into consecutive virtual registers
    encoder.emit_push_reg(X86Register::RDI);
    encoder.emit_push_reg(X86Register::RSI);
    encoder.emit_sub_reg_imm32(X86Register::RSP, 8);

    encoder.emit_xor_reg_reg(X86Register::RDI, X86Register::RDI);
    encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::RSP);
    encoder.emit_mov_reg_imm32(X86Register::RDX, 4);
    encoder.emit_mov_reg_imm32(X86Register::RAX, encoder.is_64bit() ? 0 : 3);  // sys_read
    if (!encoder.is_64bit()) {
        encoder.emit_mov_reg_reg(X86Register::RBX, X86Register::RDI);  // fd
        encoder.emit_mov_reg_reg(X86Register::RCX, X86Register::RSI);  // buf
    }
    encoder.emit_syscall();

    for (size_t i = 0; i < 4 && (reg + i) < 134; i++) {
        encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX);
        if (i == 0) {
            encoder.emit_raw_byte(0x8A);
            encoder.emit_raw_byte(0x04);
            encoder.emit_raw_byte(0x24);
        } else {
            encoder.emit_raw_byte(0x8A);
            encoder.emit_raw_byte(0x44);
            encoder.emit_raw_byte(0x24);
            encoder.emit_raw_byte(static_cast<uint8_t>(i));
        }
        spill_virtual_value(static_cast<uint8_t>(reg + i), X86Register::RAX);
    }

    encoder.emit_add_reg_imm32(X86Register::RSP, 8);
    encoder.emit_pop_reg(X86Register::RSI);
    encoder.emit_pop_reg(X86Register::RDI);
}

void DISAToX86Compiler::translate_instr(uint8_t reg, uint8_t port) {
    // The VM's INSTR reads up to maxLength (the register operand's byte
    // value) chars from the port device and stores only the string LENGTH
    // in the register — the content is discarded, so the read(2) return
    // value is the result. Unattached ports read an empty string: 0.
    flush_all_registers();
    clear_cached_registers();

    encoder.emit_push_reg(X86Register::RDI);
    encoder.emit_push_reg(X86Register::RSI);
    encoder.emit_sub_reg_imm32(X86Register::RSP, 256);  // maxLength <= 255 buffer

    if (port == 0x01 || port == 0x00) {
        restore_virtual_value(reg, X86Register::RAX);
        // maxLength is a byte in the VM (read_port_string takes uint8_t)
        encoder.emit_raw_byte(0x0F); encoder.emit_raw_byte(0xB6);
        encoder.emit_raw_byte(0xD0);                        // movzx edx, al
        encoder.emit_mov_reg_imm32(X86Register::RDI, 0);    // fd = stdin
        encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::RSP);
        encoder.emit_mov_reg_imm32(X86Register::RAX, encoder.is_64bit() ? 0 : 3);  // sys_read
        if (!encoder.is_64bit()) {
            encoder.emit_mov_reg_reg(X86Register::RBX, X86Register::RDI);  // fd
            encoder.emit_mov_reg_reg(X86Register::RCX, X86Register::RSI);  // buf
        }
        encoder.emit_syscall();
    } else {
        encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX);
    }

    // Length lands in the register as a byte, like the VM's
    // static_cast<uint8_t>(value.length()).
    encoder.emit_raw_byte(0x0F); encoder.emit_raw_byte(0xB6);
    encoder.emit_raw_byte(0xC0);                            // movzx eax, al
    spill_virtual_value(reg, X86Register::RAX);

    encoder.emit_add_reg_imm32(X86Register::RSP, 256);
    encoder.emit_pop_reg(X86Register::RSI);
    encoder.emit_pop_reg(X86Register::RDI);
}

// --- Individual instruction translators ---

void DISAToX86Compiler::translate_nop() {
    encoder.emit_nop();
}

void DISAToX86Compiler::translate_halt() {
    encoder.emit_mov_reg_imm32(X86Register::RDI, 0);
    if (!encoder.is_64bit()) {
        encoder.emit_mov_reg_reg(X86Register::RBX, X86Register::RDI);  // exit code
    }
    encoder.emit_mov_reg_imm32(X86Register::RAX, encoder.is_64bit() ? 60 : 1); // exit
    encoder.emit_syscall();
    encoder.emit_raw_byte(0xEB);
    encoder.emit_raw_byte(0xFE);
}

void DISAToX86Compiler::translate_load_imm(uint8_t reg, uint64_t immediate) {
    // Peephole: if this virtual register is already cached in a physical
    // register holding this exact constant, the reload-store round trip is
    // a self-copy — skip it entirely (common with loop-idiom reloads).
    auto cached = reg_state_map.find(reg);
    if (cached != reg_state_map.end() && cached->second.loaded &&
        cached->second.phys == constant_regs_[reg] &&
        constant_values_.count(reg) && constant_values_[reg] == immediate &&
        !slot_contains_valid[reg]) {
        reg_alloc.update_lru_custom(reg);
        return;
    }
    acquire_physical(reg);
    X86Register phys = reg_state_map[reg].phys;
    reg_state_map[reg] = {phys, true, false};
    if (immediate <= 0xFFFFFFFF) {
        // 32-bit immediate form (sign-extended) when the value fits —
        // 4-6 bytes instead of the 10-byte movabs. The VM's
        // set_register_32 ZERO-extends the value into the 64-bit register,
        // so for imm32 >= 2^31 the sign-extended C7 form diverges from the
        // VM (e.g. 4294967243 loads as 0xFFFFFFFFFFFFFFCB instead of
        // 0x00000000FFFFFFCB). Restore the VM semantics by re-materializing
        // the zero-extended value in the full register.
        uint32_t imm32 = static_cast<uint32_t>(immediate);
        if (imm32 >= 0x80000000u) {
            encoder.emit_mov_reg_imm32(phys, static_cast<int32_t>(imm32));
            encoder.emit_mov_reg_reg32(phys, phys);  // zero-extend
        } else {
            encoder.emit_mov_reg_imm32(phys, static_cast<int32_t>(immediate));
        }
    } else {
        encoder.emit_mov_reg_imm64(phys, immediate);
    }
    constant_regs_[reg] = phys;
    constant_values_[reg] = immediate;
    spill_virtual_value(reg, phys);
}

void DISAToX86Compiler::translate_add(uint8_t dst_reg, uint8_t src_reg) {
    X86Register src = get_loaded_physical(src_reg);
    X86Register dst = get_writable_physical(dst_reg);
    if (reg_state_map[dst_reg].phys != dst) {
        dst = reg_state_map[dst_reg].phys;
    }
    // 32-bit family: the VM masks results with get_operand_mask()
    // (0xFFFFFFFF in the VM's 32-bit mode) and zero-extends on write-back.
    // The 32-bit x86 form does both in one instruction.
    encoder.emit_add_reg_reg32(dst, src);
}

void DISAToX86Compiler::translate_sub(uint8_t dst_reg, uint8_t src_reg) {
    X86Register src = get_loaded_physical(src_reg);
    X86Register dst = get_writable_physical(dst_reg);
    if (reg_state_map[dst_reg].phys != dst) {
        dst = reg_state_map[dst_reg].phys;
    }
    encoder.emit_sub_reg_reg32(dst, src);
}

void DISAToX86Compiler::translate_mov(uint8_t dst_reg, uint8_t src_reg) {
    if (dst_reg == src_reg) return;
    X86Register src = get_loaded_physical(src_reg);
    X86Register dst = get_writable_physical(dst_reg);
    // If src got evicted, re-load
    if (reg_state_map.find(src_reg) == reg_state_map.end() || !reg_state_map[src_reg].loaded) {
        restore_virtual_value(src_reg, dst);
    } else {
        src = reg_state_map[src_reg].phys;
        if (dst == src) {
            // Peephole: dst and src landed on the same physical register —
            // the copy is a no-op. (R0-R7 write-through below still needs
            // to run when the destination slot is not yet valid.)
            auto valid_it = slot_contains_valid.find(dst_reg);
            if (dst_reg >= 8 || (valid_it != slot_contains_valid.end() && valid_it->second)) {
                mark_dirty(dst_reg);
                return;
            }
        }
        encoder.emit_mov_reg_reg(dst, src);
    }
    // Store through to the slot immediately. Relying on dirty+flush breaks
    // INT80 arg slots (R0-R7): the emulations read the SLOTS, and any code
    // path that evicts or resets the cache entry before the flush loses the
    // value. The slot is the single source of truth — keep it authoritative.
    spill_virtual_value(dst_reg, dst);
}

void DISAToX86Compiler::translate_cmp(uint8_t reg1, uint8_t reg2) {
    X86Register r2 = get_loaded_physical(reg2);
    X86Register r1 = get_loaded_physical(reg1);
    // 32-bit CMP: the VM's handle_cmp masks the subtraction to 32 bits and
    // derives ZERO/SIGN/CARRY from the 32-bit result - CMP r32 reproduces
    // those flag semantics exactly. The 64-bit CMP made signed comparisons
    // of i32 values >= 2^31 (negative i32 held zero-extended) invert: e.g.
    // `let big = 4294967243; if big > 100` was TRUE natively, FALSE on the VM.
    encoder.emit_cmp_reg_reg32(r1, r2);
}

void DISAToX86Compiler::translate_inc(uint8_t reg) {
    X86Register phys = get_writable_physical(reg);
    encoder.emit_inc_reg32(phys);
}

void DISAToX86Compiler::translate_dec(uint8_t reg) {
    X86Register phys = get_writable_physical(reg);
    encoder.emit_dec_reg32(phys);
}

void DISAToX86Compiler::translate_neg(uint8_t reg) {
    X86Register phys = get_writable_physical(reg);
    encoder.emit_neg_reg(phys);
}

void DISAToX86Compiler::translate_not(uint8_t reg) {
    X86Register phys = get_writable_physical(reg);
    encoder.emit_not_reg(phys);
}

void DISAToX86Compiler::translate_mul(uint8_t dst_reg, uint8_t src_reg) {    X86Register src = get_loaded_physical(src_reg);
    X86Register dst = get_writable_physical(dst_reg);
    // 32-bit IMUL: the low 32 bits of the product, zero-extended - exactly
    // the VM's handle_mul (full product then masked with get_operand_mask()
    // in the VM's 32-bit mode). The former 64-bit IMUL left bits 32-63
    // live, so `d * d / 100` with d = -53 divided the unmasked product
    // 0xFFFFFF9600000AF9 where the VM divides 2809.
    encoder.emit_imul_reg_reg32(dst, src);
}

void DISAToX86Compiler::translate_div(uint8_t dst_reg, uint8_t src_reg, bool is32) {
    // Compile-time divisor peephole (32-bit family only): when the divisor
    // virtual register holds a known nonzero constant, replace the ~20-40
    // cycle hardware DIV with multiply-by-reciprocal. With
    // M = ceil(2^64 / D), (N * M) >> 64 == N / D exactly for every N
    // < 2^32 (verified exhaustively for boundary values and sampled for a
    // large divisor set; N < 2^32 is guaranteed by the 32-bit mask below).
    // The VM computes DIV as unsigned division of zero-extended 32-bit
    // operands (handle_div via get_register_32).
    if (is32) {
        auto cv = constant_values_.find(src_reg);
        if (cv != constant_values_.end() && cv->second > 0 && cv->second <= 0xFFFFFFFFull) {
            const uint64_t D = cv->second;
            flush_all_registers();
            clear_cached_registers();

            restore_virtual_value(dst_reg, X86Register::RAX);
            encoder.emit_mov_reg_reg32(X86Register::RAX, X86Register::RAX); // N < 2^32

            if (D == 1) {
                // N / 1 = N: RAX already holds it.
                spill_virtual_value(dst_reg, X86Register::RAX);
                return;
            }
            const uint64_t M = ((1ull << 63) / D) * 2 + ((((1ull << 63) % D) * 2 + D - 1) / D);
            // = ceil(2^64 / D) computed without 128-bit literals
            encoder.emit_mov_reg_imm64(X86Register::R11, M);
            encoder.emit_mul_reg(X86Register::R11);          // RDX = (N*M) >> 64 = Q
            spill_virtual_value(dst_reg, X86Register::RDX);
            return;
        }
    }

    // x86 DIV uses RDX:RAX / r/m -> RAX quotient, RDX remainder
    // VM semantics: dst = dst / src (single-width)
    // Save state, load operands into RAX/RCX, execute DIV, store back.
    flush_all_registers();
    clear_cached_registers();

    // Load dividend into RAX, divisor into RCX
    restore_virtual_value(dst_reg, X86Register::RAX);
    restore_virtual_value(src_reg, X86Register::RCX);
    if (is32) {
        // The VM reads 32-bit DIV operands via get_register_32 (zero-
        // extended low word); 64-bit producers (SUB64 etc.) can leave bits
        // 32-63 set that the VM would mask away.
        encoder.emit_mov_reg_reg32(X86Register::RAX, X86Register::RAX);
        encoder.emit_mov_reg_reg32(X86Register::RCX, X86Register::RCX);
    }

    // Zero-extend into RDX for DIV
    encoder.emit_xor_reg_reg(X86Register::RDX, X86Register::RDX);

    // DIV rcx → RAX = quotient, RDX = remainder
    encoder.emit_div_reg(X86Register::RCX);

    // Store quotient back to dst, remainder to virtual reg 2 (RDX)
    spill_virtual_value(dst_reg, X86Register::RAX);
    spill_virtual_value(2, X86Register::RDX);

    clear_cached_registers();
}

void DISAToX86Compiler::translate_mod(uint8_t dst_reg, uint8_t src_reg, bool is32) {
    // Compile-time divisor peephole (32-bit family): with M = ceil(2^64/D),
    // Q = (N*M) >> 64 equals N/D exactly (see translate_div), and the
    // remainder follows as N - Q*D - one IMUL + one SUB instead of a
    // hardware DIV.
    if (is32) {
        auto cv = constant_values_.find(src_reg);
        if (cv != constant_values_.end() && cv->second > 0 && cv->second <= 0xFFFFFFFFull) {
            const uint64_t D = cv->second;
            flush_all_registers();
            clear_cached_registers();

            restore_virtual_value(dst_reg, X86Register::RAX);
            encoder.emit_mov_reg_reg32(X86Register::RAX, X86Register::RAX); // N < 2^32

            if (D == 1) {
                // N % 1 = 0
                encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX);
                spill_virtual_value(dst_reg, X86Register::RAX);
                return;
            }
            const uint64_t M = ((1ull << 63) / D) * 2 + ((((1ull << 63) % D) * 2 + D - 1) / D);
            encoder.emit_mov_reg_imm64(X86Register::R11, M);
            encoder.emit_mul_reg(X86Register::R11);          // RDX = Q
            restore_virtual_value(src_reg, X86Register::RCX); // D
            encoder.emit_imul_reg_reg(X86Register::RDX, X86Register::RCX); // RDX = Q*D
            restore_virtual_value(dst_reg, X86Register::RAX); // N (slot unchanged)
            encoder.emit_sub_reg_reg(X86Register::RAX, X86Register::RDX);  // N - Q*D
            spill_virtual_value(dst_reg, X86Register::RAX);
            return;
        }
    }

    // x86 DIV clobbers RDX:RAX — follow translate_div's safe pattern:
    // flush + clear the cache, use RAX/RCX as scratch, store the remainder.
    flush_all_registers();
    clear_cached_registers();

    restore_virtual_value(dst_reg, X86Register::RAX);
    restore_virtual_value(src_reg, X86Register::RCX);
    if (is32) {
        // Same operand-width mask as translate_div: the VM's 32-bit MOD
        // divides the zero-extended low words.
        encoder.emit_mov_reg_reg32(X86Register::RAX, X86Register::RAX);
        encoder.emit_mov_reg_reg32(X86Register::RCX, X86Register::RCX);
    }
    encoder.emit_xor_reg_reg(X86Register::RDX, X86Register::RDX);
    encoder.emit_div_reg(X86Register::RCX);

    // Remainder in RDX — spill to dst's slot (cache is clear, this is the
    // only copy, so mark the slot valid and leave the cache empty).
    spill_virtual_value(dst_reg, X86Register::RDX);
}

void DISAToX86Compiler::translate_and(uint8_t dst_reg, uint8_t src_reg) {
    X86Register src = get_loaded_physical(src_reg);
    X86Register dst = get_writable_physical(dst_reg);
    encoder.emit_and_reg_reg32(dst, src);
}

void DISAToX86Compiler::translate_or(uint8_t dst_reg, uint8_t src_reg) {
    X86Register src = get_loaded_physical(src_reg);
    X86Register dst = get_writable_physical(dst_reg);
    encoder.emit_or_reg_reg32(dst, src);
}

void DISAToX86Compiler::translate_xor(uint8_t dst_reg, uint8_t src_reg) {
    X86Register src = get_loaded_physical(src_reg);
    X86Register dst = get_writable_physical(dst_reg);
    encoder.emit_xor_reg_reg32(dst, src);
}

// SHL/SHR encode (dst_reg, imm8) — the second operand is the shift
// AMOUNT, not a register (matches enc_shift in the assembler and the
// VM's handle_shl/handle_shr). x86 shifts > 1 bit by CL only, so large
// amounts decompose into two immediate shifts.
void DISAToX86Compiler::translate_shl(uint8_t dst_reg, uint8_t amount) {
    X86Register dst = get_writable_physical(dst_reg);
    if (amount <= 1) {
        encoder.emit_shl_reg_imm8_32(dst, static_cast<uint8_t>(amount));
    } else {
        encoder.emit_shl_reg_imm8_32(dst, 1);
        encoder.emit_shl_reg_imm8_32(dst, static_cast<uint8_t>(amount - 1));
    }
}

void DISAToX86Compiler::translate_shr(uint8_t dst_reg, uint8_t amount) {
    X86Register dst = get_writable_physical(dst_reg);
    if (amount <= 1) {
        encoder.emit_shr_reg_imm8_32(dst, static_cast<uint8_t>(amount));
    } else {
        encoder.emit_shr_reg_imm8_32(dst, 1);
        encoder.emit_shr_reg_imm8_32(dst, static_cast<uint8_t>(amount - 1));
    }
}

// --- Memory operations ---
// WIDE prefix (item 6): when set, the next LOAD/STORE(imm)/SWAP accesses a
// 4-byte little-endian dword instead of a byte. On the native target this
// compiles to plain 32-bit mov loads/stores — the whole point of the prefix.
// The latch self-clears after one memory instruction, matching the VM.

void DISAToX86Compiler::translate_load(uint8_t dst_reg, uint8_t addr_reg, int32_t offset, bool force_wide) {
    bool wide = force_wide || wide_pending_;
    wide_pending_ = false;
    X86Register dst = get_writable_physical(dst_reg);
    if (addr_reg == 0) {
        if (wide) {
            encoder.emit_mov_reg_mem32(dst, X86Register::RSI, offset);
        } else {
            encoder.emit_movzx_reg_mem8(dst, X86Register::RSI, offset);
        }
        return;
    }

    X86Register addr = get_loaded_physical(addr_reg);
    if (wide) {
        encoder.emit_mov_reg_mem32(dst, addr, offset);
    } else {
        encoder.emit_movzx_reg_mem8(dst, addr, offset);
    }
}

void DISAToX86Compiler::translate_store_imm(uint8_t src_reg, const uint8_t* operands, bool force_wide) {
    // STORE src, imm_addr — store to VM address (direct)
    bool wide = force_wide || wide_pending_;
    wide_pending_ = false;
    X86Register src = get_loaded_physical(src_reg);
    uint32_t vm_addr = read_imm32(operands);
    // RSI + vm_addr = real address
    if (wide) {
        encoder.emit_mov_mem_reg(X86Register::RSI, static_cast<int32_t>(vm_addr), src);
    } else {
        encoder.emit_mov_mem32_reg(X86Register::RSI, static_cast<int32_t>(vm_addr), src);
    }
}

void DISAToX86Compiler::translate_store(uint8_t addr_reg, int32_t offset, uint8_t src_reg) {
    bool wide = wide_pending_;
    wide_pending_ = false;
    X86Register addr = get_loaded_physical(addr_reg);
    X86Register src = get_loaded_physical(src_reg);
    if (wide) {
        encoder.emit_mov_mem32_reg(addr, offset, src);
    } else {
        encoder.emit_mov_mem8_reg8(addr, offset, src);
    }
}

void DISAToX86Compiler::translate_loadr(uint8_t dst_reg, uint8_t addr_reg) {
    bool wide = wide_pending_;
    wide_pending_ = false;
    X86Register addr = get_loaded_physical(addr_reg);
    X86Register dst = get_writable_physical(dst_reg);
    // VM address in addr_reg → real address = RSI + VM_address
    encoder.emit_add_reg_reg(addr, X86Register::RSI); // addr += memory base
    if (wide) {
        encoder.emit_mov_reg_mem32(dst, addr, 0);     // WIDE: dword load
    } else {
        encoder.emit_movzx_reg_mem8(dst, addr, 0);    // LOADR loads one byte
    }
    encoder.emit_sub_reg_reg(addr, X86Register::RSI); // restore VM addr
}

void DISAToX86Compiler::translate_storer(uint8_t addr_reg, uint8_t src_reg) {
    bool wide = wide_pending_;
    wide_pending_ = false;
    X86Register addr = get_loaded_physical(addr_reg);
    X86Register src = get_loaded_physical(src_reg);
    // VM address in addr_reg → real address = RSI + VM_address
    encoder.emit_add_reg_reg(addr, X86Register::RSI); // addr += memory base
    if (wide) {
        encoder.emit_mov_mem32_reg(addr, 0, src);     // WIDE: dword store
    } else {
        encoder.emit_mov_mem8_reg8(addr, 0, src);     // STORER writes one byte
    }
    encoder.emit_sub_reg_reg(addr, X86Register::RSI); // restore addr
}

void DISAToX86Compiler::translate_lea(uint8_t dst_reg, uint32_t addr) {
    translate_load_imm(dst_reg, addr);
}

void DISAToX86Compiler::translate_lea_rodata(uint8_t dst_reg, uint32_t rodata_offset) {
    // LEA_RODATA reg, off — resolve to the .rodata blob appended after the
    // compiled code (compile_program appends it after the INT80 runtime).
    // The rel32 depends on the final layout (runtime size isn't known at
    // emit time), so record a fixup site and patch after the layout exists.
    flush_all_registers();
    clear_cached_registers();
    rodata_used_ = true;
    rodata_min_size_ = std::max(rodata_min_size_, static_cast<size_t>(rodata_offset) + 1);
    acquire_physical(dst_reg);
    X86Register phys = reg_state_map[dst_reg].phys;
    reg_state_map[dst_reg] = {phys, true, false};
    encoder.emit_lea_rip_rel32(phys, 0);  // placeholder rel32
    // fixup: position of the rel32 = size - 4; target = code_end + off
    rodata_fixups_.push_back({encoder.size() - 4,
                              static_cast<uint64_t>(rodata_offset)});
    spill_virtual_value(dst_reg, phys);
}

void DISAToX86Compiler::translate_swap(uint8_t reg, uint32_t vm_addr) {
    bool wide = wide_pending_;
    wide_pending_ = false;
    // SWAP reg, [imm32_addr] — the bytecode carries a 4-byte address like
    // LOAD/STORE, not an address register. Swap: reg gets the memory byte
    // (or dword with WIDE), memory gets the register's low byte/dword.
    X86Register val = get_loaded_physical(reg);
    if (wide) {
        encoder.emit_mov_reg_mem32(X86Register::RDX, X86Register::RSI, static_cast<int32_t>(vm_addr));
        encoder.emit_mov_mem32_reg(X86Register::RSI, static_cast<int32_t>(vm_addr), val);
    } else {
        encoder.emit_movzx_reg_mem8(X86Register::RDX, X86Register::RSI, static_cast<int32_t>(vm_addr));
        encoder.emit_mov_mem8_reg8(X86Register::RSI, static_cast<int32_t>(vm_addr), val);
    }
    X86Register dst = get_writable_physical(reg);
    if (dst != X86Register::RDX) {
        encoder.emit_mov_reg_reg(dst, X86Register::RDX);
    }
}

// --- Stack operations ---

void DISAToX86Compiler::translate_push(uint8_t reg) {
    if (!encoder.is_64bit()) {
        // Legacy 32-bit target keeps native-stack push/pop: pairs
        // round-trip there, and the VM SP slot is not tracked in that
        // mode (the entry prologue does not import it).
        X86Register phys = get_loaded_physical(reg);
        encoder.emit_push_reg(phys);
        return;
    }
    // VM parity: the VM stack lives in VM memory — 32-bit values, SP in
    // the R4 slot, mem32[SP-4] = value. Programs read pushed values back
    // through VM addresses (MOV RCX, RSP + INT 0x80), which the old
    // native-machine-stack PUSH never satisfied (the byte read back was
    // always 0). CALL/RET still use the native stack for return
    // addresses, so the VM SP is authoritative only within a function —
    // the VM moves its stack across calls, native does not.
    flush_all_registers();
    clear_cached_registers();

    restore_virtual_value(reg, X86Register::RAX);
    restore_virtual_value(4, X86Register::RDX);
    encoder.emit_sub_reg_imm32(X86Register::RDX, 4);
    emit_resolve_vm_addr(X86Register::RDI, X86Register::RDX);
    encoder.emit_raw_byte(0x89);            // mov dword [rdi], eax
    encoder.emit_raw_byte(0x07);
    spill_virtual_value(4, X86Register::RDX);
}

void DISAToX86Compiler::translate_pop(uint8_t reg) {
    if (!encoder.is_64bit()) {
        X86Register phys = get_writable_physical(reg);
        encoder.emit_pop_reg(phys);
        return;
    }
    // VM parity: value = mem32[SP] zero-extended, SP += 4 (see PUSH).
    flush_all_registers();
    clear_cached_registers();

    restore_virtual_value(4, X86Register::RDX);
    emit_resolve_vm_addr(X86Register::RDI, X86Register::RDX);
    encoder.emit_raw_byte(0x8B);            // mov eax, dword [rdi]
    encoder.emit_raw_byte(0x07);
    encoder.emit_add_reg_imm32(X86Register::RDX, 4);
    spill_virtual_value(4, X86Register::RDX);
    spill_virtual_value(reg, X86Register::RAX);
}

void DISAToX86Compiler::translate_push_arg() {
    emit_runtime_fallback("push_arg");
}

void DISAToX86Compiler::translate_pop_arg() {
    emit_runtime_fallback("pop_arg");
}

void DISAToX86Compiler::translate_push_flag() {
    emit_runtime_fallback("push_flag");
}

void DISAToX86Compiler::translate_pop_flag() {
    emit_runtime_fallback("pop_flag");
}

// --- Control flow ---

void DISAToX86Compiler::translate_jmp(uint32_t target_address) {
    flush_all_registers();
    clear_cached_registers();  // jump target may be reached with different register states
    auto& label = get_or_create_label(target_address);
    encoder.emit_jmp_label(label);
}

void DISAToX86Compiler::translate_jz(uint32_t target_address) {
    flush_all_registers();
    clear_cached_registers();  // jump target may be reached with different register states
    auto& label = get_or_create_label(target_address);
    encoder.emit_jz_label(label);
}

void DISAToX86Compiler::translate_jnz(uint32_t target_address) {
    flush_all_registers();
    clear_cached_registers();  // jump target may be reached with different register states
    auto& label = get_or_create_label(target_address);
    encoder.emit_jnz_label(label);
}

void DISAToX86Compiler::translate_js(uint32_t target_address) {
    flush_all_registers();
    clear_cached_registers();  // jump target may be reached with different register states
    auto& label = get_or_create_label(target_address);
    encoder.emit_js_label(label);
}

void DISAToX86Compiler::translate_jns(uint32_t target_address) {
    flush_all_registers();
    clear_cached_registers();  // jump target may be reached with different register states
    auto& label = get_or_create_label(target_address);
    encoder.emit_jns_label(label);
}

void DISAToX86Compiler::translate_jc(uint32_t target_address) {
    flush_all_registers();
    clear_cached_registers();  // jump target may be reached with different register states
    auto& label = get_or_create_label(target_address);
    encoder.emit_jc_label(label);
}

void DISAToX86Compiler::translate_jnc(uint32_t target_address) {
    flush_all_registers();
    clear_cached_registers();  // jump target may be reached with different register states
    auto& label = get_or_create_label(target_address);
    encoder.emit_jnc_label(label);
}

void DISAToX86Compiler::translate_jo(uint32_t target_address) {
    flush_all_registers();
    clear_cached_registers();  // jump target may be reached with different register states
    auto& label = get_or_create_label(target_address);
    encoder.emit_jo_label(label);
}

void DISAToX86Compiler::translate_jno(uint32_t target_address) {
    flush_all_registers();
    clear_cached_registers();  // jump target may be reached with different register states
    auto& label = get_or_create_label(target_address);
    encoder.emit_jno_label(label);
}

void DISAToX86Compiler::translate_jg(uint32_t target_address) {
    flush_all_registers();
    clear_cached_registers();  // jump target may be reached with different register states
    auto& label = get_or_create_label(target_address);
    encoder.emit_jg_label(label);
}

void DISAToX86Compiler::translate_jl(uint32_t target_address) {
    flush_all_registers();
    clear_cached_registers();  // jump target may be reached with different register states
    auto& label = get_or_create_label(target_address);
    encoder.emit_jl_label(label);
}

void DISAToX86Compiler::translate_jge(uint32_t target_address) {
    flush_all_registers();
    clear_cached_registers();  // jump target may be reached with different register states
    auto& label = get_or_create_label(target_address);
    encoder.emit_jge_label(label);
}

void DISAToX86Compiler::translate_jle(uint32_t target_address) {
    flush_all_registers();
    clear_cached_registers();  // jump target may be reached with different register states
    auto& label = get_or_create_label(target_address);
    encoder.emit_jle_label(label);
}

void DISAToX86Compiler::translate_call(uint32_t target_address) {
    flush_all_registers();
    // Callee may redefine any register — cached constants are stale.
    constant_regs_.clear();
    constant_values_.clear();

    // In 32-bit mode, skip the spill-frame save/restore since R10/R11 alias
    // with allocatable registers and the Demi code handles its own calling convention.
    if (!encoder.is_64bit()) {
        clear_cached_registers();
        auto& label = get_or_create_label(target_address);
        if (label.bound) {
            int32_t offset = static_cast<int32_t>(label.position - (encoder.size() + 5));
            encoder.emit_call_rel32(offset);
        } else {
            label.unresolved_jumps.push_back(encoder.size() + 1);
            encoder.emit_call_rel32(0);
        }
        return;
    }

    // --- 64-bit SysV calling convention ---
    //
    // VM R0-R7 (arguments/return) live in frame-relative spill slots,
    // written through on every definition (see get_writable_physical).
    //
    // Call sequence (System V AMD64):
    //   1. push rsi (VM memory base) — the arg loads overwrite it, and the
    //      callee recovers the base from [rbp+16] (this slot, above its
    //      return address) at prologue time
    //   2. load VM R0-R3 from the caller's slots into rdi, rsi, rdx, rcx
    //   3. pad the stack so the call lands 16-byte aligned
    //   4. call
    //   5. callee epilogue puts R0 into rax and rets
    //   6. caller stores rax into its own R0 slot, pops the base back
    //
    // The callee's frame is built entirely below the caller's, so the
    // caller's slots are never touched by the callee. No arg block, no
    // 8-slot copy round trip.
    static const X86Register kSysVArgRegs[4] = {
        X86Register::RDI, X86Register::RSI, X86Register::RDX, X86Register::RCX
    };
    // VM SP/FP hand-off: SysV arguments only carry R0-R3, but .dem stack
    // frames build relative to R5 and reserve below R4. Park the caller's
    // values in VM-memory cells (RSI is still the VM base here — the arg
    // loads below clobber it); the callee prologue imports them.
    {
        int32_t r4_off = spill_slots[4];
        int32_t r5_off = spill_slots[5];
        encoder.emit_mov_reg_mem(X86Register::RAX, X86Register::RBP, r4_off);
        encoder.emit_mov_mem_reg(X86Register::RSI, VM_SP_SLOT, X86Register::RAX);
        encoder.emit_mov_reg_mem(X86Register::RAX, X86Register::RBP, r5_off);
        encoder.emit_mov_mem_reg(X86Register::RSI, VM_FP_SLOT, X86Register::RAX);
        slot_contains_valid[4] = true;
        slot_contains_valid[5] = true;
    }
    encoder.emit_push_reg(X86Register::RSI);   // VM memory base → [rbp+16] for the callee
    for (uint8_t v = 0; v < 4; ++v) {
        int32_t off = spill_slots[v];
        encoder.emit_mov_reg_mem(kSysVArgRegs[v], X86Register::RBP, off);
    }

    // Stack alignment (SysV): the prologue did 1 (rbp) + 5 (rbx,r12-r15)
    // = 6 pushes + 0x4b0 sub. 0x4b0 % 16 == 0, 6 pushes → rsp%16 == 8
    // (from the 16-aligned entry rsp). +1 (this rsi push) → 0. Pad 8 so
    // the call pushes retaddr onto a 16-aligned rsp: the callee's entry
    // sees rsp%16 == 8, and its own push rbp realigns to 0. Per SysV.
    encoder.emit_sub_reg_imm32(X86Register::RSP, 8);

    // Call
    auto& label = get_or_create_label(target_address);
    if (label.bound) {
        int32_t offset = static_cast<int32_t>(label.position - (encoder.size() + 5));
        encoder.emit_call_rel32(offset);
    } else {
        label.unresolved_jumps.push_back(encoder.size() + 1);
        encoder.emit_call_rel32(0);
    }

    // Deallocate the alignment pad
    encoder.emit_add_reg_imm32(X86Register::RSP, 8);

    // Return value: rax → caller's R0 slot (before restoring RSI, which the
    // callee may also have used as scratch — the callee restores it, but the
    // return value must land in the slot regardless)
    {
        int32_t r0_off = spill_slots[0];
        encoder.emit_mov_mem_reg(X86Register::RBP, r0_off, X86Register::RAX);
        slot_contains_valid[0] = true;
    }

    // Restore the VM memory base (clobbered by the arg loads)
    encoder.emit_pop_reg(X86Register::RSI);
}

void DISAToX86Compiler::translate_ret() {
    flush_all_registers();

    // 64-bit: emit the epilogue inline. Code after a RET in the bytecode is
    // typically the next function (each gets its own callee prologue at its
    // label), so falling through would enter it without a call frame.
    // The inline epilogue unwinds this function's callee frame and returns
    // to the call site; [rsp] then points at the caller's copy area, which
    // translate_call's restore sequence consumes.
    if (encoder.is_64bit()) {
        emit_function_epilogue();
        return;
    }

    // 32-bit: emit ret directly since the epilogue doesn't restore
    // callee-saved regs that weren't saved (only RBX + RBP).
    clear_cached_registers();
    encoder.emit_ret();
}

// --- Jump target management ---

void DISAToX86Compiler::scan_for_jump_targets(const std::vector<uint8_t>& bytecode) {
    size_t pos = 0;
    while (pos < bytecode.size()) {
        uint8_t opcode_byte = bytecode[pos];
        Opcode opcode = static_cast<Opcode>(opcode_byte);

        // For jump instructions, record the target address
        switch (opcode) {
            case Opcode::JMP:
            case Opcode::JZ:
            case Opcode::JNZ:
            case Opcode::JS:
            case Opcode::JNS:
            case Opcode::JC:
            case Opcode::JNC:
            case Opcode::JO:
            case Opcode::JNO:
            case Opcode::JG:
            case Opcode::JL:
            case Opcode::JGE:
            case Opcode::JLE:
                function_has_calls = true;
                if (pos + 5 <= bytecode.size()) {
                    uint32_t target = 0;
                    for (int i = 0; i < 4; i++) {
                        target |= static_cast<uint32_t>(bytecode[pos + 1 + i]) << (i * 8);
                    }
                    if (target < bytecode.size()) {
                        get_or_create_label(target);
                    }
                }
                break;
            case Opcode::CALL:
                function_has_calls = true;
                if (pos + 5 <= bytecode.size()) {
                    uint32_t target = 0;
                    for (int i = 0; i < 4; i++) {
                        target |= static_cast<uint32_t>(bytecode[pos + 1 + i]) << (i * 8);
                    }
                    if (target < bytecode.size()) {
                        get_or_create_label(target);
                        call_target_addresses[static_cast<size_t>(target)] = true;
                    }
                }
                break;
            default:
                break;
        }

        size_t len = get_instruction_length(opcode_byte, bytecode.data(), pos, bytecode.size());
        pos += len;
    }
}

void DISAToX86Compiler::resolve_jump_targets() {
}

X86Encoder::Label& DISAToX86Compiler::get_or_create_label(size_t bytecode_address) {
    auto it = jump_targets.find(bytecode_address);
    if (it != jump_targets.end()) {
        return it->second.x86_label;
    }
    JumpTarget jt;
    jt.bytecode_address = bytecode_address;
    jt.x86_label = encoder.create_label();
    jump_targets[bytecode_address] = jt;
    return jump_targets[bytecode_address].x86_label;
}

// --- Runtime helpers ---

void DISAToX86Compiler::emit_runtime_fallback([[maybe_unused]] const char* reason) {
    encoder.emit_int3();
}

void DISAToX86Compiler::emit_runtime_call([[maybe_unused]] const char* function_name) {
    encoder.emit_int3();
}

void DISAToX86Compiler::emit_device_io_call([[maybe_unused]] uint16_t device_id, [[maybe_unused]] bool is_input) {
    encoder.emit_int3();
}

// --- Stubs for other declaration methods ---

void DISAToX86Compiler::setup_function_prologue() {
    emit_function_prologue();
}

void DISAToX86Compiler::setup_function_epilogue() {
    emit_function_epilogue();
}

void DISAToX86Compiler::emit_stack_frame_setup([[maybe_unused]] size_t local_vars_size) {
}

void DISAToX86Compiler::emit_stack_frame_teardown() {
}

void DISAToX86Compiler::optimize_register_usage() {
}

void DISAToX86Compiler::eliminate_redundant_moves() {
}

void DISAToX86Compiler::fold_constant_operations() {
}

void DISAToX86Compiler::print_compilation_stats() const {
    std::cout << "DISA Compilation Stats:\n";
    std::cout << "  Code size: " << encoder.size() << " bytes\n";
    std::cout << "  Jump targets: " << jump_targets.size() << "\n";
    std::cout << "  Functions: " << function_addresses.size() << "\n";
}

// --- Helper to extract immediate values from operands ---

uint32_t DISAToX86Compiler::read_imm32(const uint8_t* ptr) const {
    if (!ptr) return 0;
    uint32_t val = 0;
    for (int i = 0; i < 4; i++) {
        val |= static_cast<uint32_t>(ptr[i]) << (i * 8);
    }
    return val;
}

uint64_t DISAToX86Compiler::read_imm64_ptr(const uint8_t* ptr) const {
    if (!ptr) return 0;
    uint64_t val = 0;
    for (int i = 0; i < 8; i++) {
        val |= static_cast<uint64_t>(ptr[i]) << (i * 8);
    }
    return val;
}

// --- INT 0x80 syscall translation ---
// Maps the x86 32-bit INT 0x80 ABI used by the examples onto Linux x86-64
// syscalls while preserving Demi's VM register/memory model.
//
// The heavy handler code is emitted ONCE per program (emit_int80_runtime);
// each INT80 instruction compiles to a small call-site stub that loads its
// R0-R7 slots into the runtime's expected registers and CALLs it. This is
// what keeps stdlib-heavy programs (arrays.dem) from inlining hundreds of
// copies of the same handler code.
void DISAToX86Compiler::emit_resolve_vm_addr(X86Register dst, X86Register vm_reg) {
    // VM addresses are uniform offsets from the memory base (RSI): the
    // native heap lives inside the VM memory region at 0x10000, matching
    // VM-mode addressing, so a single flat translation serves every
    // pointer argument — blob externs included (r15 = RSI at the call).
    encoder.emit_mov_reg_reg(dst, X86Register::RSI);
    encoder.emit_add_reg_reg(dst, vm_reg);
}

void DISAToX86Compiler::translate_int80() {
    // In 32-bit mode, INT 0x80 IS the native ABI — no remapping needed.
    // But buffer pointers in Demi registers are bytecode offsets;
    // they need the memory base (ESI) added.
    //
    // Demi register numbering: RAX=0, RCX=1, RDX=2, RBX=3.
    // x86 assembly names: EAX→Demi0, ECX→Demi1, EDX→Demi2, EBX→Demi3.
    // 32-bit int 0x80 ABI: eax=syscall, ebx=arg1, ecx=arg2, edx=arg3.
    if (!encoder.is_64bit()) {
        flush_all_registers();
        clear_cached_registers();
        
        // Restore Demi regs into int 0x80 ABI layout:
        // EAX (Demi 0) → syscall number
        // EBX (Demi 3) → arg1 (fd or subcall#)
        // ECX (Demi 1) → arg2 (buffer offset or args array offset)
        // EDX (Demi 2) → arg3 (length, unused for socketcall)
        restore_virtual_value(0, X86Register::RAX);  // Demi 0 (EAX) → syscall number
        restore_virtual_value(3, X86Register::RBX);  // Demi 3 (EBX) → arg1
        restore_virtual_value(1, X86Register::RCX);  // Demi 1 (ECX) → arg2 (bytecode offset)
        restore_virtual_value(2, X86Register::RDX);  // Demi 2 (EDX) → arg3
        
        // For socketcall(102): patch pointer args in the args array.
        // The args array is at [RSI + ECX]. Each arg is a 32-bit value.
        // Sub-calls with pointer args: bind(2), connect(3), accept(5),
        // send(9), recv(10). Those args need RSI added.
        //
        // Use EDI as scratch — it's unused in the 32-bit int 0x80 ABI here.
        auto sc32_skip    = encoder.create_label();
        auto sc32_socket  = encoder.create_label();
        auto sc32_bind    = encoder.create_label();
        auto sc32_connect = encoder.create_label();
        auto sc32_listen  = encoder.create_label();
        auto sc32_accept  = encoder.create_label();
        auto sc32_send    = encoder.create_label();
        auto sc32_recv    = encoder.create_label();
        auto sc32_done    = encoder.create_label();

        encoder.emit_cmp_reg_imm32(X86Register::RAX, 102);
        encoder.emit_jnz_label(sc32_skip);

        // Dispatch on sub-call (EBX = Demi reg 3)
        encoder.emit_cmp_reg_imm32(X86Register::RBX, 1);
        encoder.emit_jz_label(sc32_socket);
        encoder.emit_cmp_reg_imm32(X86Register::RBX, 2);
        encoder.emit_jz_label(sc32_bind);
        encoder.emit_cmp_reg_imm32(X86Register::RBX, 3);
        encoder.emit_jz_label(sc32_connect);
        encoder.emit_cmp_reg_imm32(X86Register::RBX, 4);
        encoder.emit_jz_label(sc32_listen);
        encoder.emit_cmp_reg_imm32(X86Register::RBX, 5);
        encoder.emit_jz_label(sc32_accept);
        encoder.emit_cmp_reg_imm32(X86Register::RBX, 9);
        encoder.emit_jz_label(sc32_send);
        encoder.emit_cmp_reg_imm32(X86Register::RBX, 10);
        encoder.emit_jz_label(sc32_recv);
        encoder.emit_jmp_label(sc32_done);  // unknown sub-call: pass through as-is

        // socket(1): all ints — no patching needed
        encoder.bind_label(sc32_socket);
        encoder.emit_jmp_label(sc32_done);

        // bind(2): args[1] is a sockaddr pointer → add ESI
        encoder.bind_label(sc32_bind);
        encoder.emit_push_reg(X86Register::RAX);  // save syscall#
        encoder.emit_mov_reg_reg(X86Register::RDI, X86Register::RCX);
        encoder.emit_add_reg_reg(X86Register::RDI, X86Register::RSI);  // EDI = &args[0]
        encoder.emit_mov_reg_mem(X86Register::R8, X86Register::RDI, 4); // EAX=args[1]
        encoder.emit_add_reg_reg(X86Register::R8, X86Register::RSI);    // += ESI
        encoder.emit_mov_mem_reg(X86Register::RDI, 4, X86Register::R8); // store back
        encoder.emit_pop_reg(X86Register::RAX);   // restore syscall#
        encoder.emit_jmp_label(sc32_done);

        // connect(3): args[1] is a sockaddr pointer → add ESI
        encoder.bind_label(sc32_connect);
        encoder.emit_push_reg(X86Register::RAX);
        encoder.emit_mov_reg_reg(X86Register::RDI, X86Register::RCX);
        encoder.emit_add_reg_reg(X86Register::RDI, X86Register::RSI);
        encoder.emit_mov_reg_mem(X86Register::R8, X86Register::RDI, 4);
        encoder.emit_add_reg_reg(X86Register::R8, X86Register::RSI);
        encoder.emit_mov_mem_reg(X86Register::RDI, 4, X86Register::R8);
        encoder.emit_pop_reg(X86Register::RAX);
        encoder.emit_jmp_label(sc32_done);

        // listen(4): all ints — no patching needed
        encoder.bind_label(sc32_listen);
        encoder.emit_jmp_label(sc32_done);

        // accept(5): args[1] and args[2] are pointers → add ESI
        encoder.bind_label(sc32_accept);
        encoder.emit_push_reg(X86Register::RAX);
        encoder.emit_mov_reg_reg(X86Register::RDI, X86Register::RCX);
        encoder.emit_add_reg_reg(X86Register::RDI, X86Register::RSI);
        encoder.emit_mov_reg_mem(X86Register::R8, X86Register::RDI, 4);   // args[1]
        encoder.emit_add_reg_reg(X86Register::R8, X86Register::RSI);
        encoder.emit_mov_mem_reg(X86Register::RDI, 4, X86Register::R8);
        encoder.emit_mov_reg_mem(X86Register::R8, X86Register::RDI, 8);   // args[2]
        encoder.emit_add_reg_reg(X86Register::R8, X86Register::RSI);
        encoder.emit_mov_mem_reg(X86Register::RDI, 8, X86Register::R8);
        encoder.emit_pop_reg(X86Register::RAX);
        encoder.emit_jmp_label(sc32_done);

        // send(9): args[1] is a buf pointer → add ESI
        encoder.bind_label(sc32_send);
        encoder.emit_push_reg(X86Register::RAX);
        encoder.emit_mov_reg_reg(X86Register::RDI, X86Register::RCX);
        encoder.emit_add_reg_reg(X86Register::RDI, X86Register::RSI);
        encoder.emit_mov_reg_mem(X86Register::R8, X86Register::RDI, 4);
        encoder.emit_add_reg_reg(X86Register::R8, X86Register::RSI);
        encoder.emit_mov_mem_reg(X86Register::RDI, 4, X86Register::R8);
        encoder.emit_pop_reg(X86Register::RAX);
        encoder.emit_jmp_label(sc32_done);

        // recv(10): args[1] is a buf pointer → add ESI
        encoder.bind_label(sc32_recv);
        encoder.emit_push_reg(X86Register::RAX);
        encoder.emit_mov_reg_reg(X86Register::RDI, X86Register::RCX);
        encoder.emit_add_reg_reg(X86Register::RDI, X86Register::RSI);
        encoder.emit_mov_reg_mem(X86Register::R8, X86Register::RDI, 4);
        encoder.emit_add_reg_reg(X86Register::R8, X86Register::RSI);
        encoder.emit_mov_mem_reg(X86Register::RDI, 4, X86Register::R8);
        encoder.emit_pop_reg(X86Register::RAX);
        encoder.emit_jmp_label(sc32_done);

        encoder.bind_label(sc32_done);
        // Fall through to: add ESI to ECX, then int 0x80
        encoder.bind_label(sc32_skip);
        
        // Convert buffer offset to real address: ECX = ESI + bytecode_offset
        encoder.emit_add_reg_reg(X86Register::RCX, X86Register::RSI);
        
        encoder.emit_syscall();  // emits int 0x80
        spill_virtual_value(0, X86Register::RAX);  // return value
        return;
    }

    // 64-bit: emit a call-site stub into the shared INT80 runtime.
    // The runtime reads args from the caller's pinned R0-R7 spill slots via
    // the RBP passed in RAX, and writes R0 (return) back through the same
    // base. flush_all before the call: the runtime may clobber every
    // allocatable register; all state lives in the spill slots.
    flush_all_registers();
    clear_cached_registers();

    // INT 0x81 = external (stdlib) call. With an extern library linked in,
    // lower the site to a direct call into the blob. The IRGenerator always
    // emits LOAD_IMM R6, <extern id> immediately before INT 0x81, so the id
    // is recovered statically from the preceding 6-byte LOAD_IMM. ASM!
    // blocks hand-write the id load, and the DASM assembler encodes
    // MOV R6, <imm> as a 10-byte LOAD_IMM64 for every register 32 bits
    // wide or wider, so accept that form too (checked at pos-10). Without a
    // library, fall through to the INT80 runtime, which reports the
    // unknown vector.
    if (encoder.is_64bit() && !extern_symbol_offsets_.empty() && current_program) {
        auto try_load_imm_form = [&](size_t opcode_pos, uint8_t load_imm_op,
                                     size_t reg_pos, size_t imm_pos) -> std::optional<uint64_t> {
            if (current_bytecode_pos < opcode_pos + 1) return std::nullopt;
            if ((*current_program)[current_bytecode_pos - opcode_pos] != load_imm_op) return std::nullopt;
            if ((*current_program)[current_bytecode_pos - reg_pos] != 6) return std::nullopt;
            uint64_t extern_id = 0;
            for (int i = 0; i < 4; ++i) {
                extern_id |= static_cast<uint64_t>((*current_program)[current_bytecode_pos - imm_pos + i]) << (i * 8);
            }
            return extern_id;
        };
        std::optional<uint64_t> extern_id;
        if (current_bytecode_pos >= 6) {
            extern_id = try_load_imm_form(6, static_cast<uint8_t>(Opcode::LOAD_IMM), 5, 4);
        }
        if (!extern_id && current_bytecode_pos >= 10) {
            // LOAD_IMM64: opcode(1) + reg(1) + 8-byte imm; the id lives in
            // the low 4 bytes of the immediate.
            if ((*current_program)[current_bytecode_pos - 10] == static_cast<uint8_t>(Opcode::LOAD_IMM64) &&
                (*current_program)[current_bytecode_pos - 9] == 6) {
                uint64_t id = 0;
                for (int i = 0; i < 4; ++i) {
                    id |= static_cast<uint64_t>((*current_program)[current_bytecode_pos - 8 + i]) << (i * 8);
                }
                extern_id = id;
            }
        }
        if (extern_id) {
            auto sym_it = extern_symbol_offsets_.find(*extern_id);
            if (sym_it != extern_symbol_offsets_.end()) {
                emit_extern_call(sym_it->second);
                return;
            }
        }
    }

    int80_used_ = true;
    encoder.emit_mov_reg_reg(X86Register::RAX, X86Register::RBP); // pass caller frame
    encoder.emit_call_label(int80_runtime_label_);
    // The INT80 handler redefines VM R0 (and may write VM memory); any
    // cached-constant identity is stale on return.
    constant_regs_.clear();
    constant_values_.clear();
}

// Exception family (0x42 sub-ops), native target. V1: the language-level
// throw compiles to a graceful trap — write a one-line notice to stderr and
// exit(1). TRY_PUSH/TRY_POP/GETOBJ compile to no-ops (the pad stack only
// matters when a throw can unwind, which native v1 does not do). Programs
// using try/catch/throw should target the VM for full semantics; this keeps
// native builds of exception-using code well-defined instead of faulting.
void DISAToX86Compiler::translate_exception_family() {
    if (!current_program || current_bytecode_pos + 1 >= current_program->size()) {
        translate_halt();
        return;
    }
    const uint8_t sub_op = (*current_program)[current_bytecode_pos + 1];
    if (sub_op == 0x00) {
        // THROW: build the notice on the stack, write(2, msg, len), exit(1).
        // The message bytes go in as immediate stores (no rodata plumbing).
        static const char msg[] = "native: uncaught exception, halting\n";
        encoder.emit_sub_reg_imm32(X86Register::RSP, 64);
        for (size_t i = 0; i < sizeof(msg) - 1; i += 8) {
            uint64_t chunk = 0;
            for (size_t b = 0; b < 8 && i + b < sizeof(msg) - 1; ++b) {
                chunk |= static_cast<uint64_t>(
                    static_cast<uint8_t>(msg[i + b])) << (8 * b);
            }
            encoder.emit_mov_reg_imm64(X86Register::RAX, chunk);
            encoder.emit_mov_mem_reg(X86Register::RSP, static_cast<int32_t>(i),
                                     X86Register::RAX);
        }
        encoder.emit_mov_reg_imm32(X86Register::RAX, 1);   // SYS_write
        encoder.emit_mov_reg_imm32(X86Register::RDI, 2);   // fd = stderr
        encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::RSP);
        encoder.emit_mov_reg_imm32(X86Register::RDX, sizeof(msg) - 1);
        encoder.emit_syscall();
        encoder.emit_add_reg_imm32(X86Register::RSP, 64);
        encoder.emit_mov_reg_imm32(X86Register::RDI, 1);   // exit code 1
        encoder.emit_mov_reg_imm32(X86Register::RAX, 60);  // SYS_exit
        encoder.emit_syscall();
        return;
    }
    // TRY_PUSH / TRY_POP / GETOBJ: no-ops on native v1. GETOBJ would leave
    // the destination register stale — zero it defensively when present.
    if (sub_op == 0x03 && current_bytecode_pos + 2 < current_program->size()) {
        // Zero the destination register (encoding: 42 03 reg).
        const uint8_t reg_id = (*current_program)[current_bytecode_pos + 2];
        // Map the Demi register id through the standard temp mapping used
        // elsewhere: R0-R7 are the pinned frame slots — reload 0 into it.
        if (reg_id < 8) {
            X86Register phys = get_writable_physical(reg_id);
            encoder.emit_xor_reg_reg(phys, phys);
            spill_virtual_value(reg_id, phys);
        }
    }
}

// Lower one extern (stdlib) call site. Mirrors the VM-function call
// sequence (push VM base, load R0-R3 into SysV arg registers, align, call,
// store R0, pop base). r14 = NULL — no engine ABI block, so stdlib_emit
// falls back to a raw write(1). r15 = 0 — native builds pass native
// .rodata addresses for strings, and the callee's r15-relative translation
// must be a no-op. r14/r15 are callee-saved on both sides, so no post-call
// cleanup. The call target is patched after the final layout via
// extern_fixups_.
void DISAToX86Compiler::emit_extern_call(uint64_t blob_offset) {
    static const X86Register kSysVArgRegs[4] = {
        X86Register::RDI, X86Register::RSI, X86Register::RDX, X86Register::RCX
    };
    flush_all_registers();
    clear_cached_registers();

    // r15 = VM memory base BEFORE the arg loads overwrite RSI: every
    // pointer argument is a VM-space offset (strings included — the .dem
    // frontend lowers string literals to VM-memory stores on the native
    // target) and the callee translates with `host = r15 + arg`.
    // r14 = NULL: no engine ABI block, so stdlib_emit uses raw write(1).
    encoder.emit_mov_reg_reg(X86Register::R15, X86Register::RSI);
    encoder.emit_xor_reg_reg(X86Register::R14, X86Register::R14);
    encoder.emit_push_reg(X86Register::RSI);   // VM memory base for restore

    // Dynamic stack alignment: nested .dem frames make the call-site rsp
    // parity vary, and libc (e.g. _dl_open's movdqa) requires the standard
    // SysV invariant — rsp%16 == 0 at the call instruction, so the callee
    // sees rsp%16 == 8 after the return address is pushed. Compute the pad
    // from rsp itself; r11 is scratch (caller-saved, dead across the call,
    // and the return value rides in rax which must survive untouched):
    //   mov r11, rsp       49 89 E3
    //   and rsp, -16       48 81 E4 F0 FF FF FF   (round down)
    //   sub rsp, 8         48 81 EC 08 00 00 00   (→ rsp%16 == 0 at call)
    //   push r11           41 53                  (park the original rsp)
    for (uint8_t v = 0; v < 4; ++v) {
        encoder.emit_mov_reg_mem(kSysVArgRegs[v], X86Register::RBP, arg_slot_offset(v));
    }
    encoder.emit_mov_reg_reg(X86Register::R11, X86Register::RSP);
    encoder.emit_and_reg_imm32(X86Register::RSP, -16);
    encoder.emit_sub_reg_imm32(X86Register::RSP, 8);
    encoder.emit_push_reg(X86Register::R11);

    // call rel32 into the blob — target unknown until the blob is appended
    extern_fixups_.push_back({encoder.size() + 1, blob_offset});
    encoder.emit_call_rel32(0);

    // pop rsp restores rsp to its pre-call value from the parked slot and
    // leaves rax (the return value) untouched.
    encoder.emit_pop_reg(X86Register::RSP);

    encoder.emit_mov_mem_reg(X86Register::RBP, arg_slot_offset(0), X86Register::RAX);
    slot_contains_valid[0] = true;

    encoder.emit_pop_reg(X86Register::RSI);
}

// Emit the shared INT80 runtime routine once, before the entry point.
// Entry protocol: RAX = caller's RBP; RSI = VM memory base.
// Caller frame layout (pinned arg slots): [base + arg_slot_offset(v)] = VM Rv.
// Clobbers all allocatable registers; preserves nothing (call sites flush).
void DISAToX86Compiler::emit_int80_runtime() {
    // Callee-saved invariant: the runtime is callable from any function
    // whose prologue only saves rbx+r12-r15 (SysV-correct save set), so it
    // must preserve those five across the whole dispatch. R12 is used by
    // the array handlers; R13/R14 hold the VM base scratch. Push once at
    // entry, pop at every exit (label_done + label_exit).
    encoder.emit_push_reg(X86Register::RBX);
    encoder.emit_push_reg(X86Register::R12);
    encoder.emit_push_reg(X86Register::R13);
    encoder.emit_push_reg(X86Register::R14);
    encoder.emit_push_reg(X86Register::R15);

    // R10 = caller frame base
    encoder.emit_mov_reg_reg(X86Register::R10, X86Register::RAX);

    // R11 = syscall number: VM R0 from the caller's slot
    encoder.emit_mov_reg_mem(X86Register::R11, X86Register::R10, arg_slot_offset(0));

    auto label_exit = encoder.create_label();
    auto label_read = encoder.create_label();
    auto label_write = encoder.create_label();
    auto label_open = encoder.create_label();
    auto label_close = encoder.create_label();
    auto label_socketcall = encoder.create_label();
    auto label_unknown = encoder.create_label();
    auto label_print_int = encoder.create_label();
    auto label_done = encoder.create_label();

    encoder.emit_cmp_reg_imm32(X86Register::R11, 1);
    encoder.emit_jz_label(label_exit);
    encoder.emit_cmp_reg_imm32(X86Register::R11, 3);
    encoder.emit_jz_label(label_read);
    encoder.emit_cmp_reg_imm32(X86Register::R11, 4);
    encoder.emit_jz_label(label_write);
    encoder.emit_cmp_reg_imm32(X86Register::R11, 5);
    encoder.emit_jz_label(label_open);
    encoder.emit_cmp_reg_imm32(X86Register::R11, 6);
    encoder.emit_jz_label(label_close);
    encoder.emit_cmp_reg_imm32(X86Register::R11, 102);
    encoder.emit_jz_label(label_socketcall);
    encoder.emit_jmp_label(label_unknown);

    encoder.bind_label(label_exit);
    encoder.emit_mov_reg_mem(X86Register::RDI, X86Register::R10, arg_slot_offset(3)); // VM R3 -> exit code
    encoder.emit_mov_reg_imm32(X86Register::RAX, 60); // exit
    encoder.emit_syscall();

    encoder.bind_label(label_read);
    // RSI holds the VM memory base at runtime entry (the call site saves
    // and restores it around the call). The buffer address = base + offset;
    // RSI gets clobbered by that addition, so stash the base in a
    // callee-saved register first (R13 — free here, and preserved across
    // the syscall which only clobbers RCX/R11).
    encoder.emit_mov_reg_reg(X86Register::R13, X86Register::RSI);     // R13 = VM base
    encoder.emit_mov_reg_mem(X86Register::RDI, X86Register::R10, arg_slot_offset(3)); // fd
    encoder.emit_mov_reg_mem(X86Register::R8,  X86Register::R10, arg_slot_offset(1)); // VM buffer offset
    encoder.emit_add_reg_reg(X86Register::RSI, X86Register::R8);      // buf real addr
    encoder.emit_mov_reg_mem(X86Register::RDX, X86Register::R10, arg_slot_offset(2)); // count
    encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX); // read
    encoder.emit_syscall();
    encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX); // ret
    encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::R13);     // restore VM base
    encoder.emit_jmp_label(label_done);

    encoder.bind_label(label_write);
    encoder.emit_mov_reg_reg(X86Register::R13, X86Register::RSI);     // R13 = VM base
    encoder.emit_mov_reg_mem(X86Register::RDI, X86Register::R10, arg_slot_offset(3)); // fd
    encoder.emit_mov_reg_mem(X86Register::R8,  X86Register::R10, arg_slot_offset(1)); // VM buffer offset
    encoder.emit_add_reg_reg(X86Register::RSI, X86Register::R8);      // buf real addr
    encoder.emit_mov_reg_mem(X86Register::RDX, X86Register::R10, arg_slot_offset(2)); // count
    encoder.emit_mov_reg_imm32(X86Register::RAX, 1); // write
    encoder.emit_syscall();
    encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX); // ret
    encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::R13);     // restore VM base
    encoder.emit_jmp_label(label_done);

    encoder.bind_label(label_open);
    encoder.emit_mov_reg_reg(X86Register::R13, X86Register::RSI);     // R13 = VM base
    encoder.emit_mov_reg_mem(X86Register::R8,  X86Register::R10, arg_slot_offset(3)); // VM path offset
    encoder.emit_mov_reg_reg(X86Register::RDI, X86Register::R13);
    encoder.emit_add_reg_reg(X86Register::RDI, X86Register::R8);      // path real addr
    encoder.emit_mov_reg_mem(X86Register::RSI, X86Register::R10, arg_slot_offset(1)); // flags
    encoder.emit_mov_reg_mem(X86Register::RDX, X86Register::R10, arg_slot_offset(2)); // mode
    encoder.emit_mov_reg_imm32(X86Register::RAX, 2); // open
    encoder.emit_syscall();
    encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
    encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::R13);     // restore VM base
    encoder.emit_jmp_label(label_done);

    encoder.bind_label(label_close);
    encoder.emit_mov_reg_mem(X86Register::RDI, X86Register::R10, arg_slot_offset(3)); // fd
    encoder.emit_mov_reg_imm32(X86Register::RAX, 3); // close
    encoder.emit_syscall();
    encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
    encoder.emit_jmp_label(label_done);

    // ── socketcall (102) — i386 multiplexer → x86-64 syscalls ──────────
    // Demi reg layout: 0=EAX=102, 3=EBX=subcall#, 1=ECX=args_array_offset
    // The args array lives in Demi memory at [RSI + offset]. Each arg is a
    // 32-bit value. Pointer args are bytecode offsets → add the VM base
    // (RSI, still live here) to resolve. R13 = &args[0] (real address);
    // pointer args are dwords in the array holding VM offsets — resolve
    // each through the base stashed in R14.
    encoder.bind_label(label_socketcall);
    encoder.emit_mov_reg_reg(X86Register::R14, X86Register::RSI);   // R14 = VM base

    encoder.emit_mov_reg_mem(X86Register::R12, X86Register::R10, arg_slot_offset(3)); // subcall#
    encoder.emit_mov_reg_mem(X86Register::R13, X86Register::R10, arg_slot_offset(1)); // args array offset
    encoder.emit_add_reg_reg(X86Register::R13, X86Register::RSI); // R13 = &args[0]

    auto sc_socket  = encoder.create_label();
    auto sc_bind    = encoder.create_label();
    auto sc_connect = encoder.create_label();
    auto sc_listen  = encoder.create_label();
    auto sc_accept  = encoder.create_label();
    auto sc_send    = encoder.create_label();
    auto sc_recv    = encoder.create_label();
    auto sc_done    = encoder.create_label();

    encoder.emit_cmp_reg_imm32(X86Register::R12, 1);
    encoder.emit_jz_label(sc_socket);
    encoder.emit_cmp_reg_imm32(X86Register::R12, 2);
    encoder.emit_jz_label(sc_bind);
    encoder.emit_cmp_reg_imm32(X86Register::R12, 3);
    encoder.emit_jz_label(sc_connect);
    encoder.emit_cmp_reg_imm32(X86Register::R12, 4);
    encoder.emit_jz_label(sc_listen);
    encoder.emit_cmp_reg_imm32(X86Register::R12, 5);
    encoder.emit_jz_label(sc_accept);
    encoder.emit_cmp_reg_imm32(X86Register::R12, 9);
    encoder.emit_jz_label(sc_send);
    encoder.emit_cmp_reg_imm32(X86Register::R12, 10);
    encoder.emit_jz_label(sc_recv);
    // fall through: restore stack and go to unknown
    encoder.emit_jmp_label(label_unknown);

    // Helper: load args[n] → reg, optionally resolve pointer args through
    // the VM base stashed in R14 (arg dwords hold VM offsets; arena/low
    // memory both live in VM space).
    // Args are 32-bit dwords — load with the 32-bit form (zero-extends) so
    // adjacent args array entries don't leak into the upper 32 bits.
    #define EMIT_LOAD_ARG_INT(dst, arg_n) \
        encoder.emit_mov_reg_mem32(X86Register::dst, X86Register::R13, (arg_n)*4)
    #define EMIT_LOAD_ARG_PTR(dst, arg_n) \
        encoder.emit_mov_reg_mem32(X86Register::dst, X86Register::R13, (arg_n)*4); \
        encoder.emit_add_reg_reg(X86Register::dst, X86Register::R14)

    // socket(domain, type, protocol) → sys_socket(41) — all ints
    encoder.bind_label(sc_socket);
    EMIT_LOAD_ARG_INT(RDI, 0);   // domain
    EMIT_LOAD_ARG_INT(RSI, 1);   // type
    EMIT_LOAD_ARG_INT(RDX, 2);   // protocol
    encoder.emit_mov_reg_imm32(X86Register::RAX, 41);
    encoder.emit_syscall();
    encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
    encoder.emit_jmp_label(sc_done);

    // bind(fd, *addr, addrlen) → sys_bind(49)
    encoder.bind_label(sc_bind);
    EMIT_LOAD_ARG_INT(RDI, 0);   // fd
    EMIT_LOAD_ARG_PTR(RSI, 1);   // addr → real pointer
    EMIT_LOAD_ARG_INT(RDX, 2);   // addrlen
    encoder.emit_mov_reg_imm32(X86Register::RAX, 49);
    encoder.emit_syscall();
    encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
    encoder.emit_jmp_label(sc_done);

    // connect(fd, *addr, addrlen) → sys_connect(42)
    encoder.bind_label(sc_connect);
    EMIT_LOAD_ARG_INT(RDI, 0);   // fd
    EMIT_LOAD_ARG_PTR(RSI, 1);   // addr → real pointer
    EMIT_LOAD_ARG_INT(RDX, 2);   // addrlen
    encoder.emit_mov_reg_imm32(X86Register::RAX, 42);
    encoder.emit_syscall();
    encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
    encoder.emit_jmp_label(sc_done);

    // listen(fd, backlog) → sys_listen(50) — all ints
    encoder.bind_label(sc_listen);
    EMIT_LOAD_ARG_INT(RDI, 0);   // fd
    EMIT_LOAD_ARG_INT(RSI, 1);   // backlog
    encoder.emit_mov_reg_imm32(X86Register::RAX, 50);
    encoder.emit_syscall();
    encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
    encoder.emit_jmp_label(sc_done);

    // accept(fd, *addr, *addrlen) → sys_accept(43)
    encoder.bind_label(sc_accept);
    EMIT_LOAD_ARG_INT(RDI, 0);   // fd
    EMIT_LOAD_ARG_PTR(RSI, 1);   // addr → real pointer
    EMIT_LOAD_ARG_PTR(RDX, 2);   // addrlen → real pointer
    encoder.emit_mov_reg_imm32(X86Register::RAX, 43);
    encoder.emit_syscall();
    encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
    encoder.emit_jmp_label(sc_done);

    // send(fd, *buf, len, flags) → sys_sendto(44)
    // x86-64 syscall args: rdi, rsi, rdx, r10, r8, r9 — flags ride in r10,
    // which normally holds the runtime frame base. Copy the frame base to
    // r15 (free here: the socketcall path only uses r12-r14) so both the
    // syscall's r10 and the slot write-back can coexist.
    encoder.bind_label(sc_send);
    encoder.emit_mov_reg_reg(X86Register::R15, X86Register::R10); // r15 = frame
    EMIT_LOAD_ARG_INT(RDI, 0);   // fd
    EMIT_LOAD_ARG_PTR(RSI, 1);   // buf → real pointer
    EMIT_LOAD_ARG_INT(RDX, 2);   // len
    EMIT_LOAD_ARG_INT(R10, 3);   // flags
    encoder.emit_xor_reg_reg(X86Register::R8, X86Register::R8);   // dest_addr = NULL
    encoder.emit_xor_reg_reg(X86Register::R9, X86Register::R9);   // addrlen = 0
    encoder.emit_mov_reg_imm32(X86Register::RAX, 44);
    encoder.emit_syscall();
    encoder.emit_mov_mem_reg(X86Register::R15, arg_slot_offset(0), X86Register::RAX);
    encoder.emit_mov_reg_reg(X86Register::R10, X86Register::R15); // restore frame
    encoder.emit_jmp_label(sc_done);

    // recv(fd, *buf, len, flags) → sys_recvfrom(45)
    encoder.bind_label(sc_recv);
    encoder.emit_mov_reg_reg(X86Register::R15, X86Register::R10); // r15 = frame
    EMIT_LOAD_ARG_INT(RDI, 0);   // fd
    EMIT_LOAD_ARG_PTR(RSI, 1);   // buf → real pointer
    EMIT_LOAD_ARG_INT(RDX, 2);   // len
    EMIT_LOAD_ARG_INT(R10, 3);   // flags
    encoder.emit_xor_reg_reg(X86Register::R8, X86Register::R8);   // src_addr = NULL
    encoder.emit_xor_reg_reg(X86Register::R9, X86Register::R9);   // addrlen = 0
    encoder.emit_mov_reg_imm32(X86Register::RAX, 45);
    encoder.emit_syscall();
    encoder.emit_mov_mem_reg(X86Register::R15, arg_slot_offset(0), X86Register::RAX);
    encoder.emit_mov_reg_reg(X86Register::R10, X86Register::R15); // restore frame
    encoder.emit_jmp_label(sc_done);

    #undef EMIT_LOAD_ARG_INT
    #undef EMIT_LOAD_ARG_PTR

    encoder.bind_label(sc_done);
    // The sub-call handlers load syscall arguments into RSI, clobbering the
    // VM memory base the runtime was entered with. R14 still holds the base
    // (saved at label_socketcall) — restore it so the next INT80 call site
    // sees a valid RSI.
    encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::R14);
    encoder.emit_jmp_label(label_done);

    encoder.bind_label(label_unknown);
    // VM-only syscalls (200+) have no Linux equivalent — emulate the useful
    // ones natively. 207 = SYS_PRINT_INT, 208 = SYS_ARRAY_NEW, 209/210 = get/set.
    auto label_array_new = encoder.create_label();
    auto label_array_get = encoder.create_label();
    auto label_array_set = encoder.create_label();
    auto label_array_len = encoder.create_label();
    auto label_sys_alloc = encoder.create_label();
    auto label_sys_argc = encoder.create_label();
    auto label_sys_argv = encoder.create_label();
    auto label_format_f32 = encoder.create_label();
    auto label_gfx_unsupported = encoder.create_label();
    encoder.emit_cmp_reg_imm32(X86Register::R11, 217);
    encoder.emit_jz_label(label_format_f32);
    encoder.emit_cmp_reg_imm32(X86Register::R11, 207);
    encoder.emit_jz_label(label_print_int);
    encoder.emit_cmp_reg_imm32(X86Register::R11, 208);
    encoder.emit_jz_label(label_array_new);
    encoder.emit_cmp_reg_imm32(X86Register::R11, 209);
    encoder.emit_jz_label(label_array_get);
    encoder.emit_cmp_reg_imm32(X86Register::R11, 210);
    encoder.emit_jz_label(label_array_set);
    encoder.emit_cmp_reg_imm32(X86Register::R11, 216);
    encoder.emit_jz_label(label_array_len);
    encoder.emit_cmp_reg_imm32(X86Register::R11, 200);
    encoder.emit_jz_label(label_sys_alloc);
    encoder.emit_cmp_reg_imm32(X86Register::R11, 222);
    encoder.emit_jz_label(label_sys_argc);
    encoder.emit_cmp_reg_imm32(X86Register::R11, 223);
    encoder.emit_jz_label(label_sys_argv);
    // GFX syscalls (218-221): VM-only (the GfxDevice lives in the engine).
    // A native build draws into the memory buffer but cannot open a
    // window — return -1 so gfx.open/present report failure and poll
    // reports quit instead of leaking -ENOSYS.
    encoder.emit_cmp_reg_imm32(X86Register::R11, 221);
    encoder.emit_jnc_label(label_gfx_unsupported);
    encoder.emit_cmp_reg_imm32(X86Register::R11, 218);
    encoder.emit_jnc_label(label_gfx_unsupported);
    encoder.emit_mov_reg_imm32(X86Register::RAX, -38); // -ENOSYS
    encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
    encoder.emit_jmp_label(label_done);

    encoder.bind_label(label_gfx_unsupported);
    encoder.emit_mov_reg_imm32(X86Register::RAX, -1);
    encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
    encoder.emit_jmp_label(label_done);

    // SYS_ALLOC (200): size in slot 3 → bump-allocate from the native
    // heap arena. Returns 0x10000 + arena_offset (VM space), or -1 on OOM.
    // Shares the heap top pointer with array.new so allocations never
    // overlap. (R15 = saved arena offset end; R12/R14 scratch.)
    encoder.bind_label(label_sys_alloc);
    {
        encoder.emit_mov_reg_mem(X86Register::RDI, X86Register::R10, arg_slot_offset(3)); // size
        // align size to 4
        encoder.emit_add_reg_imm32(X86Register::RDI, 3);
        encoder.emit_mov_reg_imm32(X86Register::R12, ~3);
        encoder.emit_and_reg_reg(X86Register::RDI, X86Register::R12);   // aligned size
        // RCX = heap top (arena offset)
        encoder.emit_mov_reg_mem(X86Register::RCX, X86Register::RSI, HEAP_TOP_SLOT);
        // bounds: heap_top + size <= 0x100000
        {
            auto sa_ok = encoder.create_label();
            encoder.emit_mov_reg_reg(X86Register::RDX, X86Register::RCX);
            encoder.emit_add_reg_reg(X86Register::RDX, X86Register::RDI);
            encoder.emit_cmp_reg_imm32(X86Register::RDX, 0x100000);
            encoder.emit_jc_label(sa_ok);
            encoder.emit_mov_reg_imm32(X86Register::RAX, -1);
            encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
            encoder.emit_jmp_label(label_done);
            encoder.bind_label(sa_ok);
        }
        // RAX = 0x10000 + heap_top (VM-space address)
        encoder.emit_mov_reg_reg(X86Register::RAX, X86Register::RCX);
        encoder.emit_add_reg_imm32(X86Register::RAX, static_cast<int32_t>(HEAP_ARENA_BASE));
        // advance heap top
        encoder.emit_add_reg_reg(X86Register::RCX, X86Register::RDI);
        encoder.emit_mov_mem_reg(X86Register::RSI, HEAP_TOP_SLOT, X86Register::RCX);
        encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
        encoder.emit_jmp_label(label_done);
    }

    // SYS_ARGC (222): the _start stub stashed the process entry RSP at
    // [RSI+ARGV_SLOT]; at kernel process entry [rsp] = argc. Read the
    // qword, take its low 32 bits.
    encoder.bind_label(label_sys_argc);
    {
        encoder.emit_mov_reg_mem(X86Register::RAX, X86Register::RSI, ARGV_RSP_SLOT);
        // argc = dword at the saved rsp
        encoder.emit_mov_reg_mem32(X86Register::RAX, X86Register::RAX, 0);
        encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
        encoder.emit_jmp_label(label_done);
    }

    // SYS_ARGV (223): copy the argv vector into VM memory. Layout (same as
    // the VM handler): [(argc+1) i32 pointers][strings]. The heap-top slot
    // allocates the block. Register plan (R13 = saved VM base throughout):
    //   RCX = entry rsp (kernel argv block), RDX = argc, R12/R15 scratch
    encoder.bind_label(label_sys_argv);
    {
        encoder.emit_mov_reg_reg(X86Register::R13, X86Register::RSI);   // VM base
        // RCX = entry rsp
        encoder.emit_mov_reg_mem(X86Register::RCX, X86Register::R13, ARGV_RSP_SLOT);
        // RDX = argc
        encoder.emit_mov_reg_mem32(X86Register::RDX, X86Register::RCX, 0);
        // Pass 1 — total size in R12: (argc+1)*4 + Σ(strlen+1)
        encoder.emit_mov_reg_reg(X86Register::R12, X86Register::RDX);
        encoder.emit_add_reg_imm32(X86Register::R12, 1);
        encoder.emit_shl_reg_imm8(X86Register::R12, 2);                 // (argc+1)*4
        {
            auto p1_done = encoder.create_label();
            auto p1_loop = encoder.create_label();
            encoder.emit_xor_reg_reg(X86Register::R9, X86Register::R9);     // Σ len
            encoder.emit_xor_reg_reg(X86Register::R15, X86Register::R15);   // i
            encoder.bind_label(p1_loop);
            encoder.emit_cmp_reg_reg(X86Register::R15, X86Register::RDX);
            encoder.emit_jnc_label(p1_done);
            // RDI = argv[i] = qword at [entry_rsp + 8 + i*8]
            encoder.emit_mov_reg_reg(X86Register::RDI, X86Register::R15);
            encoder.emit_shl_reg_imm8(X86Register::RDI, 3);
            encoder.emit_add_reg_reg(X86Register::RDI, X86Register::RCX);
            encoder.emit_mov_reg_mem(X86Register::RDI, X86Register::RDI, 8);
            // strlen via 32-bit-safe byte scan (RAX = byte scratch)
            {
                auto sl_loop = encoder.create_label();
                auto sl_done = encoder.create_label();
                encoder.emit_xor_reg_reg(X86Register::RSI, X86Register::RSI);
                encoder.bind_label(sl_loop);
                encoder.emit_movzx_reg_mem8(X86Register::RAX, X86Register::RDI, 0);
                encoder.emit_test_reg_reg(X86Register::RAX, X86Register::RAX);
                encoder.emit_jz_label(sl_done);
                encoder.emit_inc_reg(X86Register::RSI);
                encoder.emit_inc_reg(X86Register::RDI);
                encoder.emit_jmp_label(sl_loop);
                encoder.bind_label(sl_done);
            }
            encoder.emit_add_reg_reg(X86Register::R9, X86Register::RSI);
            encoder.emit_add_reg_imm32(X86Register::R9, 1);                 // + NUL
            encoder.emit_inc_reg(X86Register::R15);
            encoder.emit_jmp_label(p1_loop);
            encoder.bind_label(p1_done);
            encoder.emit_add_reg_reg(X86Register::R12, X86Register::R9);
        }
        // Allocate from the arena (heap-top discipline, align 4, 1 MiB cap)
        encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::R13);   // restore VM base (strlen clobbered it)
        encoder.emit_mov_reg_reg(X86Register::RDI, X86Register::R12);
        encoder.emit_add_reg_imm32(X86Register::RDI, 3);
        encoder.emit_mov_reg_imm32(X86Register::R14, ~3);
        encoder.emit_and_reg_reg(X86Register::RDI, X86Register::R14);   // aligned size
        encoder.emit_mov_reg_mem(X86Register::RCX, X86Register::RSI, HEAP_TOP_SLOT);
        {
            auto av_oom = encoder.create_label();
            encoder.emit_mov_reg_reg(X86Register::R8, X86Register::RCX);
            encoder.emit_add_reg_reg(X86Register::R8, X86Register::RDI);
            encoder.emit_cmp_reg_imm32(X86Register::R8, 0x100000);
            encoder.emit_jc_label(av_oom);
            encoder.emit_mov_reg_imm32(X86Register::RAX, -1);
            encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
            encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::R13);
            encoder.emit_jmp_label(label_done);
            encoder.bind_label(av_oom);
        }
        // R14 = block VM addr (0x10000 + heap_top); advance heap top
        encoder.emit_mov_reg_reg(X86Register::R14, X86Register::RCX);
        encoder.emit_add_reg_imm32(X86Register::R14, static_cast<int32_t>(HEAP_ARENA_BASE));
        encoder.emit_add_reg_reg(X86Register::RCX, X86Register::RDI);
        encoder.emit_mov_mem_reg(X86Register::RSI, HEAP_TOP_SLOT, X86Register::RCX);
        // Pass 2 — copy. RDI = real ptr-area addr; R8 = string-area offset
        // from the ptr area (VM-space pointers we store point at block+off).
        // emit_resolve_vm_addr computes dst = RSI + vm_reg, so compute the
        // real address in RAX (scratch) first, then move it into RDI —
        // calling it with dst == vm_reg would double the offset.
        encoder.emit_mov_reg_reg(X86Register::RAX, X86Register::R14);
        emit_resolve_vm_addr(X86Register::RDI, X86Register::RAX);
        // R8 = string area VM offset within the block = (argc+1)*4
        encoder.emit_mov_reg_reg(X86Register::R8, X86Register::RDX);
        encoder.emit_add_reg_imm32(X86Register::R8, 1);
        encoder.emit_shl_reg_imm8(X86Register::R8, 2);
        // reload entry rsp (pass 1 clobbered RCX)
        encoder.emit_mov_reg_mem(X86Register::R12, X86Register::R13, ARGV_RSP_SLOT);
        encoder.emit_xor_reg_reg(X86Register::R15, X86Register::R15);       // i
        {
            auto cp_done = encoder.create_label();
            auto cp_loop = encoder.create_label();
            encoder.bind_label(cp_loop);
            encoder.emit_cmp_reg_reg(X86Register::R15, X86Register::RDX);
            encoder.emit_jnc_label(cp_done);
            // R9 = argv[i]
            encoder.emit_mov_reg_reg(X86Register::R9, X86Register::R15);
            encoder.emit_shl_reg_imm8(X86Register::R9, 3);
            encoder.emit_add_reg_reg(X86Register::R9, X86Register::R12);
            encoder.emit_mov_reg_mem(X86Register::R9, X86Register::R9, 8);
            // ptr entry: block + R8 (VM-space string addr), at RDI + i*4
            {
                // RAX = &ptrs[i] (real)
                encoder.emit_mov_reg_reg(X86Register::RAX, X86Register::R15);
                encoder.emit_shl_reg_imm8(X86Register::RAX, 2);
                encoder.emit_add_reg_reg(X86Register::RAX, X86Register::RDI);
                // RCX = block + R8
                encoder.emit_mov_reg_reg(X86Register::RCX, X86Register::R14);
                encoder.emit_add_reg_reg(X86Register::RCX, X86Register::R8);
                encoder.emit_mov_mem32_reg(X86Register::RAX, 0, X86Register::RCX);
            }
            // byte-copy argv[i] → real dest = RDI + R8
            {
                auto st_done = encoder.create_label();
                auto st_loop = encoder.create_label();
                // RCX = dest real addr
                encoder.emit_mov_reg_reg(X86Register::RCX, X86Register::RDI);
                encoder.emit_add_reg_reg(X86Register::RCX, X86Register::R8);
                encoder.bind_label(st_loop);
                encoder.emit_movzx_reg_mem8(X86Register::RAX, X86Register::R9, 0);
                encoder.emit_mov_mem8_reg8(X86Register::RCX, 0, X86Register::RAX);
                encoder.emit_inc_reg(X86Register::R9);
                encoder.emit_inc_reg(X86Register::RCX);
                encoder.emit_test_reg_reg(X86Register::RAX, X86Register::RAX);
                encoder.emit_jnz_label(st_loop);
                encoder.bind_label(st_done);
                // advance R8 past the string: R8 = RCX - RDI (dest offset now)
                encoder.emit_sub_reg_reg(X86Register::RCX, X86Register::RDI);
                encoder.emit_mov_reg_reg(X86Register::R8, X86Register::RCX);
            }
            encoder.emit_inc_reg(X86Register::R15);
            encoder.emit_jmp_label(cp_loop);
            encoder.bind_label(cp_done);
            // trailing null pointer: ptrs[argc] = 0
            encoder.emit_mov_reg_reg(X86Register::RAX, X86Register::R15);
            encoder.emit_shl_reg_imm8(X86Register::RAX, 2);
            encoder.emit_add_reg_reg(X86Register::RAX, X86Register::RDI);
            encoder.emit_xor_reg_reg(X86Register::RCX, X86Register::RCX);
            encoder.emit_mov_mem32_reg(X86Register::RAX, 0, X86Register::RCX);
        }
        encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::R13);   // restore VM base
        encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::R14);
        encoder.emit_jmp_label(label_done);
    }

    // SYS_ARRAY_LEN: arr in slot 3 → R0 = dword at [arr-4] (the length header)
    encoder.bind_label(label_array_len);
    {
        encoder.emit_mov_reg_mem(X86Register::R8, X86Register::R10, arg_slot_offset(3)); // arr
        // RDX = real addr of header = resolve(arr) - 4
        emit_resolve_vm_addr(X86Register::RDX, X86Register::R8);
        encoder.emit_sub_reg_imm32(X86Register::RDX, 4);
        encoder.emit_mov_reg_mem32(X86Register::RAX, X86Register::RDX, 0);
        encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
        encoder.emit_jmp_label(label_done);
    }

    // SYS_ARRAY_GET: arr in slot 3, index in slot 1 → R0 = dword at [arr + i*4]
    // Bounds use subtraction (no unsigned wrap): arr may be -1 on error handles.
    encoder.bind_label(label_array_get);
    {
        encoder.emit_mov_reg_mem(X86Register::R8,  X86Register::R10, arg_slot_offset(3)); // arr
        encoder.emit_mov_reg_mem(X86Register::RCX, X86Register::R10, arg_slot_offset(1)); // i
        auto ag_oob = encoder.create_label();
        auto ag_have_header = encoder.create_label();
        // arr >= 4 ?
        encoder.emit_cmp_reg_imm32(X86Register::R8, 4);
        encoder.emit_jnc_label(ag_have_header);
        encoder.emit_jmp_label(ag_oob);
        encoder.bind_label(ag_have_header);
        // header check: i < [arr-4]
        emit_resolve_vm_addr(X86Register::RDX, X86Register::R8);
        encoder.emit_sub_reg_imm32(X86Register::RDX, 4);
        encoder.emit_mov_reg_mem32(X86Register::R9, X86Register::RDX, 0);
        encoder.emit_cmp_reg_reg(X86Register::RCX, X86Register::R9);
        encoder.emit_jnc_label(ag_oob);
        // RDX = real addr of arr + i*4
        emit_resolve_vm_addr(X86Register::RDX, X86Register::R8);
        encoder.emit_mov_reg_reg(X86Register::RAX, X86Register::RCX);
        encoder.emit_shl_reg_imm8(X86Register::RAX, 2);
        encoder.emit_add_reg_reg(X86Register::RDX, X86Register::RAX);
        // 32-bit load: zero-extends into RAX
        encoder.emit_mov_reg_mem32(X86Register::RAX, X86Register::RDX, 0);
        encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
        encoder.emit_jmp_label(label_done);
        encoder.bind_label(ag_oob);
        encoder.emit_mov_reg_imm32(X86Register::RAX, -1);
        encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
        encoder.emit_jmp_label(label_done);
    }

    // SYS_ARRAY_SET: arr in slot 3, index in slot 1, value in slot 2 → dword store
    // Dynamic growth: writing at or past the end allocates (i+1) slots at
    // the heap top (arena offset at [RSI+0x1FF0], init 0), copies the old
    // elements, stores the value, and returns the new data address in R0
    // so the caller can adopt it (growth = append semantics for `[]`).
    // Array addresses are VM-space: 0x10000 + arena_offset.
    // In-bounds writes return 0; failures return -1.
    encoder.bind_label(label_array_set);
    {
        encoder.emit_mov_reg_mem(X86Register::R8,  X86Register::R10, arg_slot_offset(3)); // arr
        encoder.emit_mov_reg_mem(X86Register::RCX, X86Register::R10, arg_slot_offset(1)); // i
        encoder.emit_mov_reg_mem(X86Register::RAX, X86Register::R10, arg_slot_offset(2)); // value

        // RDX = real header addr (resolve(arr) - 4); R9 = current length
        emit_resolve_vm_addr(X86Register::RDX, X86Register::R8);
        encoder.emit_sub_reg_imm32(X86Register::RDX, 4);
        encoder.emit_mov_reg_mem32(X86Register::R9, X86Register::RDX, 0);

        auto as_inbounds = encoder.create_label();
        auto as_grow = encoder.create_label();
        auto as_oob = encoder.create_label();
        // bounds: arr >= 4 (checked via JC on cmp), i vs len
        encoder.emit_cmp_reg_imm32(X86Register::R8, 4);
        encoder.emit_jc_label(as_oob);
        // i vs len
        encoder.emit_cmp_reg_reg(X86Register::RCX, X86Register::R9);
        encoder.emit_jc_label(as_inbounds);
        encoder.emit_jmp_label(as_grow);

        // ---- in-bounds store (existing array) ----
        encoder.bind_label(as_inbounds);
        emit_resolve_vm_addr(X86Register::RDX, X86Register::R8);
        encoder.emit_mov_reg_reg(X86Register::R9, X86Register::RCX);
        encoder.emit_shl_reg_imm8(X86Register::R9, 2);
        encoder.emit_add_reg_reg(X86Register::RDX, X86Register::R9);
        // native 32-bit little-endian store
        encoder.emit_mov_mem32_reg(X86Register::RDX, 0, X86Register::RAX);
        encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX);
        encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
        encoder.emit_jmp_label(label_done);

        encoder.bind_label(as_oob);
        encoder.emit_mov_reg_imm32(X86Register::RAX, -1);
        encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
        encoder.emit_jmp_label(label_done);

        // ---- grow: extend in place when the array is the last heap
        // allocation (result 0 — no adoption needed), else allocate at the
        // heap top, copy old data, and return the new address ----
        // Fixed register plan:
        //   R8=arr(vm), RCX=i, RAX=val, R9=heap_top(arena off), R10=frame base,
        //   RDI/RDX scratch, R12/R15 scratch (callee-saved in the runtime)
        encoder.bind_label(as_grow);
        {
            // R12 = current length from the [arr-4] header (real addr).
            // Needed by the in-place check below; R9 is about to become
            // the heap top so it can't hold the length anymore.
            emit_resolve_vm_addr(X86Register::R12, X86Register::R8);
            encoder.emit_sub_reg_imm32(X86Register::R12, 4);
            encoder.emit_mov_reg_mem32(X86Register::R12, X86Register::R12, 0);

            // R9 = heap top (arena offset): [RSI+0x1FF0] or 0 if unset
            encoder.emit_mov_reg_mem(X86Register::R9, X86Register::RSI, HEAP_TOP_SLOT);

            // In-place check: RDX = (arr - 0x10000) + len*4 == heap_top?
            // (arr - 0x10000 == the array header's arena offset)
            auto an_inplace = encoder.create_label();
            auto an_move = encoder.create_label();
            encoder.emit_mov_reg_reg(X86Register::RDX, X86Register::R8);
            encoder.emit_sub_reg_imm32(X86Register::RDX, static_cast<int32_t>(HEAP_ARENA_BASE));
            encoder.emit_mov_reg_reg(X86Register::RDI, X86Register::R12);
            encoder.emit_shl_reg_imm8(X86Register::RDI, 2);
            encoder.emit_add_reg_reg(X86Register::RDX, X86Register::RDI);
            encoder.emit_cmp_reg_reg(X86Register::RDX, X86Register::R9);
            encoder.emit_jz_label(an_inplace);
            encoder.emit_jmp_label(an_move);

            // ---- in-place extend: data region ends exactly at heap_top ----
            encoder.bind_label(an_inplace);
            {
                // new end (arena offset) = (arr-0x10000) + (i+1)*4 → RDI
                encoder.emit_mov_reg_reg(X86Register::RDI, X86Register::R8);
                encoder.emit_sub_reg_imm32(X86Register::RDI, static_cast<int32_t>(HEAP_ARENA_BASE));
                encoder.emit_mov_reg_reg(X86Register::R15, X86Register::RCX);
                encoder.emit_add_reg_imm32(X86Register::R15, 1);
                encoder.emit_shl_reg_imm8(X86Register::R15, 2);
                encoder.emit_add_reg_reg(X86Register::RDI, X86Register::R15);
                // header: len = i+1 at [arr-4] → RDX (real addr = resolve(arr)-4)
                emit_resolve_vm_addr(X86Register::RDX, X86Register::R8);
                encoder.emit_sub_reg_imm32(X86Register::RDX, 4);
                encoder.emit_mov_reg_mem(X86Register::R12, X86Register::R10, arg_slot_offset(1));
                encoder.emit_add_reg_imm32(X86Register::R12, 1);
                encoder.emit_mov_mem32_reg(X86Register::RDX, 0, X86Register::R12);
                // zero arena [R9(=old heap top), RDI(new end)) — real addresses
                // R15 = arena base; R12 = zero byte
                encoder.emit_mov_reg_reg(X86Register::R15, X86Register::RSI);   // VM base (uniform offsets)
                encoder.emit_add_reg_imm32(X86Register::R15, static_cast<int32_t>(HEAP_ARENA_BASE));
                encoder.emit_mov_reg_reg(X86Register::RCX, X86Register::R9);
                encoder.emit_add_reg_reg(X86Register::RCX, X86Register::R15);   // cursor real
                encoder.emit_add_reg_reg(X86Register::R15, X86Register::RDI);   // end real
                encoder.emit_xor_reg_reg(X86Register::R12, X86Register::R12);
                {
                    auto z_loop = encoder.create_label();
                    auto z_done = encoder.create_label();
                    encoder.bind_label(z_loop);
                    encoder.emit_cmp_reg_reg(X86Register::RCX, X86Register::R15);
                    encoder.emit_jnc_label(z_done);
                    encoder.emit_mov_mem8_reg8(X86Register::RCX, 0, X86Register::R12);
                    encoder.emit_add_reg_imm32(X86Register::RCX, 1);
                    encoder.emit_jmp_label(z_loop);
                    encoder.bind_label(z_done);
                }
                // value at arr + i*4 → RDX real addr (RDI was the arena end;
                // data addr = resolve(arr) + i*4)
                emit_resolve_vm_addr(X86Register::RDX, X86Register::R8);
                encoder.emit_mov_reg_mem(X86Register::RCX, X86Register::R10, arg_slot_offset(1));
                encoder.emit_shl_reg_imm8(X86Register::RCX, 2);
                encoder.emit_add_reg_reg(X86Register::RDX, X86Register::RCX);
                // value re-fetch from the caller's slot 2 — native 32-bit store
                encoder.emit_mov_reg_mem(X86Register::RAX, X86Register::R10, arg_slot_offset(2));
                encoder.emit_mov_mem32_reg(X86Register::RDX, 0, X86Register::RAX);
                // heap top = new end (RDI)
                encoder.emit_mov_mem_reg(X86Register::RSI, HEAP_TOP_SLOT, X86Register::RDI);
                encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX);
                encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
                encoder.emit_jmp_label(label_done);
            }

            // ---- move path: allocate (i+1) slots at heap_top, copy, return new addr ----
            encoder.bind_label(an_move);
            {
                // bytes = (i+1)*4 + 4 → RDI
                encoder.emit_mov_reg_reg(X86Register::RDI, X86Register::RCX);
                encoder.emit_add_reg_imm32(X86Register::RDI, 1);
                encoder.emit_shl_reg_imm8(X86Register::RDI, 2);
                encoder.emit_add_reg_imm32(X86Register::RDI, 4);
                // Bounds: heap_top + bytes <= 0x100000 (1 MiB arena) (JC = fits)
                {
                    auto an_ok = encoder.create_label();
                    encoder.emit_mov_reg_reg(X86Register::RDX, X86Register::R9);
                    encoder.emit_add_reg_reg(X86Register::RDX, X86Register::RDI);
                    encoder.emit_cmp_reg_imm32(X86Register::RDX, 0x100000);
                    encoder.emit_jc_label(an_ok);
                    encoder.emit_jmp_label(as_oob);
                    encoder.bind_label(an_ok);
                }
                // header at arena_base+heap_top: length = i+1 (R12)
                encoder.emit_mov_reg_reg(X86Register::RDX, X86Register::RSI);   // VM base (uniform offsets)
                encoder.emit_add_reg_imm32(X86Register::RDX, static_cast<int32_t>(HEAP_ARENA_BASE));
                encoder.emit_mov_reg_reg(X86Register::R15, X86Register::R9);   // save old heap_top
                encoder.emit_add_reg_reg(X86Register::RDX, X86Register::R9);
                encoder.emit_mov_reg_mem(X86Register::R12, X86Register::R10, arg_slot_offset(1));
                encoder.emit_add_reg_imm32(X86Register::R12, 1);
                encoder.emit_mov_mem32_reg(X86Register::RDX, 0, X86Register::R12);
                // Zero [heap+4, heap+bytes) — real addresses:
                // cursor = arena_base + heap_top + 4, end = cursor + bytes - 4
                encoder.emit_mov_reg_reg(X86Register::RCX, X86Register::RDX);
                encoder.emit_add_reg_imm32(X86Register::RCX, 4);
                encoder.emit_mov_reg_reg(X86Register::R15, X86Register::RCX);  // save cursor
                encoder.emit_mov_reg_reg(X86Register::R15, X86Register::RDX);  // header addr
                encoder.emit_add_reg_reg(X86Register::R15, X86Register::RDI);  // end = hdr + bytes
                encoder.emit_xor_reg_reg(X86Register::R12, X86Register::R12);
                {
                    auto an_zero_loop = encoder.create_label();
                    auto an_zero_done = encoder.create_label();
                    encoder.bind_label(an_zero_loop);
                    encoder.emit_cmp_reg_reg(X86Register::RCX, X86Register::R15);
                    encoder.emit_jnc_label(an_zero_done);
                    encoder.emit_mov_mem8_reg8(X86Register::RCX, 0, X86Register::R12);
                    encoder.emit_add_reg_imm32(X86Register::RCX, 1);
                    encoder.emit_jmp_label(an_zero_loop);
                    encoder.bind_label(an_zero_done);
                }
                // copy old data: src = resolve(arr), dst = arena_base + heap_top + 4
                emit_resolve_vm_addr(X86Register::RCX, X86Register::R8); // src
                encoder.emit_mov_reg_reg(X86Register::RDX, X86Register::RSI);   // VM base (uniform offsets)
                encoder.emit_add_reg_imm32(X86Register::RDX, static_cast<int32_t>(HEAP_ARENA_BASE));
                encoder.emit_add_reg_reg(X86Register::RDX, X86Register::R9);
                encoder.emit_add_reg_imm32(X86Register::RDX, 4);                // dst
                // count = old_len*4: old_len from the [arr-4] header
                emit_resolve_vm_addr(X86Register::R12, X86Register::R8);
                encoder.emit_sub_reg_imm32(X86Register::R12, 4);
                encoder.emit_mov_reg_mem32(X86Register::R12, X86Register::R12, 0);
                encoder.emit_shl_reg_imm8(X86Register::R12, 2);
                {
                    auto cp_loop = encoder.create_label();
                    auto cp_done = encoder.create_label();
                    encoder.emit_cmp_reg_imm32(X86Register::R12, 0);
                    encoder.emit_jz_label(cp_done);
                    encoder.bind_label(cp_loop);
                    encoder.emit_movzx_reg_mem8(X86Register::RAX, X86Register::RCX, 0);
                    encoder.emit_mov_mem8_reg8(X86Register::RDX, 0, X86Register::RAX);
                    encoder.emit_add_reg_imm32(X86Register::RCX, 1);
                    encoder.emit_add_reg_imm32(X86Register::RDX, 1);
                    encoder.emit_sub_reg_imm32(X86Register::R12, 1);
                    encoder.emit_jnz_label(cp_loop);
                    encoder.bind_label(cp_done);
                }
                // value at heap_top + 4 + i*4: addr = arena_base + heap_top + 4 + i*4.
                // i is dead — re-fetch from the caller's slot 1.
                encoder.emit_mov_reg_mem(X86Register::R12, X86Register::R10, arg_slot_offset(1));
                encoder.emit_shl_reg_imm8(X86Register::R12, 2);
                encoder.emit_mov_reg_reg(X86Register::RDX, X86Register::RSI);   // VM base (uniform offsets)
                encoder.emit_add_reg_imm32(X86Register::RDX, static_cast<int32_t>(HEAP_ARENA_BASE));
                encoder.emit_add_reg_reg(X86Register::RDX, X86Register::R9);
                encoder.emit_add_reg_imm32(X86Register::RDX, 4);
                encoder.emit_add_reg_reg(X86Register::RDX, X86Register::R12);
                encoder.emit_mov_reg_mem(X86Register::RAX, X86Register::R10, arg_slot_offset(2));
                encoder.emit_mov_mem32_reg(X86Register::RDX, 0, X86Register::RAX);
                // RAX = new data address (VM space) = 0x10000 + heap_top + 4
                encoder.emit_mov_reg_reg(X86Register::RAX, X86Register::R9);
                encoder.emit_add_reg_imm32(X86Register::RAX, 4 + static_cast<int32_t>(HEAP_ARENA_BASE));
                // Advance heap top: [RSI+0x1FF0] = heap_top + bytes = R9 + RDI
                encoder.emit_add_reg_reg(X86Register::R9, X86Register::RDI);
                encoder.emit_mov_mem_reg(X86Register::RSI, HEAP_TOP_SLOT, X86Register::R9);
                encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
                encoder.emit_jmp_label(label_done);
            }
        }
    }

        // SYS_ARRAY_NEW: size in Demi R3 → bump-allocate from the mmap'd arena.
    // Layout matches the VM: [addr-4] = length, data starts at addr.
    // Heap top (arena offset) at [RSI+0x1FF0], first use starts at 0.
    // Returns 0x10000 + arena_offset (VM space).
    // Register plan: RDI=size, RAX=bytes, RCX=cursor, R8=data start (return),
    // R9=zero byte, RDX=address scratch, R12=end.
    encoder.bind_label(label_array_new);
    encoder.emit_mov_reg_mem(X86Register::RDI, X86Register::R10, arg_slot_offset(3)); // size
    // RCX = heap top: [RSI+0x1FF0] (0 on first use — fine as an offset)
    encoder.emit_mov_reg_mem(X86Register::RCX, X86Register::RSI, HEAP_TOP_SLOT);
    // RAX = bytes = (size+1)*4
    encoder.emit_mov_reg_reg(X86Register::RAX, X86Register::RDI);
    encoder.emit_add_reg_imm32(X86Register::RAX, 1);
    encoder.emit_shl_reg_imm8(X86Register::RAX, 2);
    // Bounds: heap_top + bytes < 0x100000 → ok. x86 CMP sets CF when
    // dst < src, so carry SET means the allocation fits (JC = ok).
    {
        auto an_ok = encoder.create_label();
        encoder.emit_mov_reg_reg(X86Register::RDX, X86Register::RCX);
        encoder.emit_add_reg_reg(X86Register::RDX, X86Register::RAX);
        encoder.emit_cmp_reg_imm32(X86Register::RDX, 0x100000);
        encoder.emit_jc_label(an_ok);
        encoder.emit_mov_reg_imm32(X86Register::RAX, -1);
        encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
        encoder.emit_jmp_label(label_done);
        encoder.bind_label(an_ok);
    }
    // R8 = data start (arena offset) = heap_top + 4. This is the value
    // SYS_ARRAY_NEW must return (the VM returns addr+4 with addr = the
    // pre-bump heap top). R15 holds it across the zero/length loops —
    // R15 is callee-saved in the runtime and untouched below.
    encoder.emit_mov_reg_reg(X86Register::R8, X86Register::RCX);
    encoder.emit_add_reg_imm32(X86Register::R8, 4);
    encoder.emit_mov_reg_reg(X86Register::R15, X86Register::R8);
    encoder.emit_add_reg_imm32(X86Register::R15, static_cast<int32_t>(HEAP_ARENA_BASE));
    // Zero the data region [heap+4, heap+bytes): real addresses.
    // RCX = arena_base + heap_top + 4 (cursor), R12 = RCX + size*4 (end)
    {
        auto an_zero_loop = encoder.create_label();
        auto an_zero_done = encoder.create_label();
        encoder.emit_mov_reg_reg(X86Register::RDX, X86Register::RSI);   // VM base (uniform offsets)
                encoder.emit_add_reg_imm32(X86Register::RDX, static_cast<int32_t>(HEAP_ARENA_BASE));
        encoder.emit_add_reg_reg(X86Register::RDX, X86Register::R8);   // real data start
        encoder.emit_mov_reg_reg(X86Register::R12, X86Register::RDX);
        encoder.emit_mov_reg_mem(X86Register::RCX, X86Register::RSI, HEAP_TOP_SLOT);
        encoder.emit_mov_reg_reg(X86Register::RCX, X86Register::RDX);  // cursor = data start (real)
        encoder.emit_sub_reg_reg(X86Register::R12, X86Register::RCX);
        encoder.emit_mov_reg_mem(X86Register::RCX, X86Register::R10, arg_slot_offset(3));
        encoder.emit_shl_reg_imm8(X86Register::RCX, 2);
        encoder.emit_add_reg_reg(X86Register::R12, X86Register::RCX);  // end = start + size*4
        encoder.emit_mov_reg_reg(X86Register::RCX, X86Register::RDX);  // reset cursor
        encoder.bind_label(an_zero_loop);
        encoder.emit_cmp_reg_reg(X86Register::RCX, X86Register::R12);
        encoder.emit_jnc_label(an_zero_done);
        encoder.emit_mov_mem8_reg8(X86Register::RCX, 0, X86Register::R9);
        encoder.emit_add_reg_imm32(X86Register::RCX, 1);
        encoder.emit_jmp_label(an_zero_loop);
        encoder.bind_label(an_zero_done);
    }
    // R9 = zero already; store the length dword at arena_base + heap_top
    encoder.emit_mov_reg_reg(X86Register::RDX, X86Register::RSI);   // VM base (uniform offsets)
                encoder.emit_add_reg_imm32(X86Register::RDX, static_cast<int32_t>(HEAP_ARENA_BASE));
    encoder.emit_mov_reg_mem(X86Register::RCX, X86Register::RSI, HEAP_TOP_SLOT);
    encoder.emit_add_reg_reg(X86Register::RDX, X86Register::RCX);
    // native 32-bit length store
    encoder.emit_mov_mem32_reg(X86Register::RDX, 0, X86Register::RDI);
    // Advance heap top: [RSI+0x1FF0] = heap_top + bytes
    encoder.emit_mov_reg_mem(X86Register::RCX, X86Register::RSI, HEAP_TOP_SLOT);
    encoder.emit_add_reg_reg(X86Register::RCX, X86Register::RAX);
    encoder.emit_mov_mem_reg(X86Register::RSI, HEAP_TOP_SLOT, X86Register::RCX);
    // Return data start in VM space: 0x10000 + (pre-bump heap_top + 4) —
    // saved in R15 before the top pointer advanced.
    encoder.emit_mov_reg_reg(X86Register::RAX, X86Register::R15);
    encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
    encoder.emit_jmp_label(label_done);

// SYS_PRINT_INT: value in Demi R3 → decimal string → write(1, buf, len)
    encoder.bind_label(label_print_int);
    // R10 (caller frame) is preserved: RSI push, RSP arithmetic only.
    encoder.emit_push_reg(X86Register::RSI);
    encoder.emit_mov_reg_mem(X86Register::RDI, X86Register::R10, arg_slot_offset(3)); // value
    // Reserve a 32-byte buffer on the stack (fits 20 digits + sign + NUL)
    encoder.emit_sub_reg_imm32(X86Register::RSP, 32);
    // R12 = buffer end pointer (write digits right-to-left)
    encoder.emit_mov_reg_reg(X86Register::R12, X86Register::RSP);
    encoder.emit_add_reg_imm32(X86Register::R12, 31);
    // Handle zero and negative: track sign in RCX (0 = positive)
    encoder.emit_xor_reg_reg(X86Register::RCX, X86Register::RCX);
    auto pi_nonneg = encoder.create_label();
    auto pi_digits = encoder.create_label();
    auto pi_neg = encoder.create_label();
    auto pi_sign_done = encoder.create_label();
    encoder.emit_test_reg_reg(X86Register::RDI, X86Register::RDI);
    encoder.emit_jns_label(pi_nonneg);
    encoder.emit_mov_reg_imm32(X86Register::RCX, 1);   // negative
    encoder.emit_neg_reg(X86Register::RDI);
    encoder.bind_label(pi_nonneg);
    // Zero special-case: single '0'
    auto pi_zero = encoder.create_label();
    encoder.emit_test_reg_reg(X86Register::RDI, X86Register::RDI);
    encoder.emit_jnz_label(pi_digits);
    encoder.emit_mov_reg_imm32(X86Register::RAX, '0');
    encoder.emit_mov_mem8_reg8(X86Register::R12, 0, X86Register::RAX);
    encoder.emit_sub_reg_imm32(X86Register::R12, 1);
    encoder.emit_jmp_label(pi_sign_done);
    // Digit loop: while (val) { *--p = '0' + val % 10; val /= 10; }
    encoder.bind_label(pi_digits);
    encoder.emit_mov_reg_imm32(X86Register::RSI, 10);
    auto pi_loop = encoder.create_label();
    encoder.bind_label(pi_loop);
    encoder.emit_test_reg_reg(X86Register::RDI, X86Register::RDI);
    encoder.emit_jz_label(pi_sign_done);
    // RAX = val / 10 (quotient becomes the next value), RDX = val % 10 (digit)
    encoder.emit_mov_reg_reg(X86Register::RAX, X86Register::RDI);
    encoder.emit_xor_reg_reg(X86Register::RDX, X86Register::RDX);
    encoder.emit_div_reg(X86Register::RSI);
    encoder.emit_mov_reg_reg(X86Register::RDI, X86Register::RAX); // val /= 10
    encoder.emit_mov_reg_reg(X86Register::RAX, X86Register::RDX); // digit
    encoder.emit_add_reg_imm32(X86Register::RAX, '0');
    // BYTE store — a qword store would clobber the previously written digit
    // in the adjacent byte (digits are packed one byte apart).
    encoder.emit_mov_mem8_reg8(X86Register::R12, 0, X86Register::RAX);
    encoder.emit_sub_reg_imm32(X86Register::R12, 1);
    encoder.emit_jmp_label(pi_loop);
    encoder.bind_label(pi_sign_done);
    // Prepend '-' if negative
    auto pi_no_sign = encoder.create_label();
    encoder.emit_test_reg_reg(X86Register::RCX, X86Register::RCX);
    encoder.emit_jz_label(pi_no_sign);
    encoder.emit_mov_reg_imm32(X86Register::RAX, '-');
    encoder.emit_mov_mem8_reg8(X86Register::R12, 0, X86Register::RAX);
    encoder.emit_sub_reg_imm32(X86Register::R12, 1);
    encoder.bind_label(pi_no_sign);
    // write(1, p+1, end - (p+1))
    encoder.emit_add_reg_imm32(X86Register::R12, 1);   // first digit
    encoder.emit_mov_reg_reg(X86Register::RDX, X86Register::RSP);
    encoder.emit_add_reg_imm32(X86Register::RDX, 32);
    encoder.emit_sub_reg_reg(X86Register::RDX, X86Register::R12); // length
    encoder.emit_mov_reg_imm32(X86Register::RDI, 1);   // fd = stdout
    encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::R12);
    encoder.emit_mov_reg_imm32(X86Register::RAX, 1);   // SYS_write
    encoder.emit_syscall();
    encoder.emit_add_reg_imm32(X86Register::RSP, 32);
    encoder.emit_pop_reg(X86Register::RSI);            // restore VM memory base
    encoder.emit_xor_reg_reg(X86Register::RAX, X86Register::RAX); // ret 0
    encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RAX);
    encoder.emit_jmp_label(label_done);

    // SYS_FORMAT_F32 (217): native v1 — write a placeholder notice and
    // return the length. Full float formatting runs on the VM target (the
    // VM's syscall handler formats via snprintf); the native INT80 runtime
    // has no libc access. The .so's io_f32_to_str provides the int-part
    // fallback when called with r14 = NULL.
    encoder.bind_label(label_format_f32);
    {
        using R = X86Register;
        static const char msg[] = "<float>";
        encoder.emit_mov_reg_mem(R::RAX, R::R10, arg_slot_offset(2));  // buf
        encoder.emit_sub_reg_imm32(X86Register::RSP, 16);
        for (size_t i = 0; i < sizeof(msg) - 1; i += 8) {
            uint64_t chunk = 0;
            for (size_t b = 0; b < 8 && i + b < sizeof(msg) - 1; ++b) {
                chunk |= static_cast<uint64_t>(
                    static_cast<uint8_t>(msg[i + b])) << (8 * b);
            }
            encoder.emit_mov_reg_imm64(R::R13, chunk);
            encoder.emit_mov_mem_reg(X86Register::RSP, static_cast<int32_t>(i),
                                     X86Register::R13);
        }
        encoder.emit_mov_reg_imm32(X86Register::RAX, 1);   // SYS_write
        encoder.emit_mov_reg_imm32(X86Register::RDI, 2);   // fd = stderr
        encoder.emit_mov_reg_reg(X86Register::RSI, X86Register::RSP);
        encoder.emit_mov_reg_imm32(X86Register::RDX, sizeof(msg) - 1);
        encoder.emit_syscall();
        // return the length (the caller's buffer keeps whatever it holds)
        encoder.emit_mov_reg_mem(X86Register::RAX, R::R10, arg_slot_offset(2));
        encoder.emit_mov_reg_imm32(R::RCX, static_cast<uint32_t>(sizeof(msg) - 1));
        encoder.emit_mov_mem_reg(X86Register::R10, arg_slot_offset(0), X86Register::RCX);
        encoder.emit_add_reg_imm32(X86Register::RSP, 16);
    }
    encoder.bind_label(label_done);
    encoder.emit_pop_reg(X86Register::R15);
    encoder.emit_pop_reg(X86Register::R14);
    encoder.emit_pop_reg(X86Register::R13);
    encoder.emit_pop_reg(X86Register::R12);
    encoder.emit_pop_reg(X86Register::RBX);
    encoder.emit_ret();
}

} // namespace CodeGen
