// tools/dis_dem.cpp — disassemble Demi VM bytecode from a .dem source file
// Build: g++ -std=c++20 -I . -o /tmp/dis_dem tools/dis_dem.cpp \
//          src/language/lexer/lexer.cpp src/language/parser/parser.cpp \
//          src/language/semantic/semantic.cpp src/language/codegen/ir_generator.cpp
#include "src/language/lexer/lexer.hpp"
#include "src/language/parser/parser.hpp"
#include "src/language/semantic/semantic.hpp"
#include "src/language/codegen/ir_generator.hpp"
#include <fstream>
#include <sstream>
#include <iostream>
#include <vector>
#include <cstdint>

int main(int argc, char** argv) {
    std::ifstream f(argv[1]); std::stringstream buf; buf << f.rdbuf();
    using namespace DemiLanguage;
    Lexer lexer(buf.str()); auto tokens = lexer.tokenize();
    Parser parser(std::move(tokens)); auto mod = parser.parse();
    if (parser.has_errors()) { for (auto&e:parser.get_errors()) std::cerr<<"Parse: "<<e<<"\n"; return 1; }
    SemanticAnalyzer sema; sema.analyze(*mod);
    if (sema.has_errors()) { for (auto&e:sema.get_errors()) std::cerr<<"Sema: "<<e.message<<"\n"; return 1; }
    IRGenerator gen; auto result = gen.generate(*mod);
    const auto& bc = result.bytecode;
    std::cerr << "bytecode: " << bc.size() << " bytes\n";

    // style: 1=reg 2=reg+reg 3=reg+imm32 4=imm32-target 0=none
    struct OpDef { uint8_t op; const char* name; int style; };
    std::vector<OpDef> ops = {
        {0x01,"LOAD_IMM",3},{0x02,"ADD",2},{0x03,"SUB",2},{0x04,"MOV",2},{0x05,"JMP",4},
        {0x07,"STORE",3},{0x08,"PUSH",1},{0x09,"POP",1},{0x0a,"CMP",2},{0x0b,"JZ",4},
        {0x0c,"JNZ",4},{0x10,"MUL",2},{0x11,"DIV",2},{0x12,"INC",1},{0x13,"DEC",1},
        {0x14,"AND",2},{0x15,"OR",2},{0x16,"XOR",2},{0x17,"NOT",1},{0x18,"SHL",2},{0x19,"SHR",2},
        {0x1a,"CALL",4},{0x1b,"RET",0},{0x28,"JLE",4},{0x29,"MOD",2},{0xff,"HALT",0},
        {0x31,"OUT",2},{0x39,"OUTSTR",0},{0xcd,"INT80",0},{0x26,"JL",4},{0x27,"JGE",4},
        {0x41,"LOADR",2},{0x43,"STORER",2},
    };
    auto lookup = [&](uint8_t op) -> OpDef* {
        for (auto& d : ops) if (d.op == op) return &d;
        return nullptr;
    };
    size_t pc = 0;
    while (pc < bc.size()) {
        uint8_t op = bc[pc];
        OpDef* d = lookup(op);
        if (!d) { printf("%04zx: ?? %02x\n", pc, op); pc += 1; continue; }
        printf("%04zx: %-9s ", pc, d->name);
        int i = 1;
        switch (d->style) {
            case 0: i = 1; break;
            case 1: printf("R%d", bc[pc+1]); i=2; break;
            case 2: printf("R%d, R%d", bc[pc+1], bc[pc+2]); i=3; break;
            case 3: printf("R%d, %u", bc[pc+1],
                bc[pc+2] | (bc[pc+3]<<8) | (bc[pc+4]<<16) | ((uint32_t)bc[pc+5]<<24)); i=6; break;
            case 4: printf("0x%x", bc[pc+1] | (bc[pc+2]<<8) | (bc[pc+3]<<16) | ((uint32_t)bc[pc+4]<<24)); i=5; break;
        }
        printf("\n");
        pc += i;
    }
    return 0;
}
