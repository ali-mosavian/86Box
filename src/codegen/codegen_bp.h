#ifndef _CODEGEN_BP_H_
#define _CODEGEN_BP_H_

#include <stdint.h>

enum {
    CODEGEN_BP_NONE,
    CODEGEN_BP_P5,
    CODEGEN_BP_P6
};

/*Cycles a mispredicted branch costs; zero while no model is selected*/
extern int codegen_bp_penalty;

/*Select a model and empty the branch target buffers*/
void codegen_bp_set_model(int model);
/*Compiled code calls this once the conditional branch at pc (linear) has
  resolved: flags bit 0 is set when it was taken, bit 1 when its target is at
  or before pc. A misprediction is charged to cycles.*/
void codegen_bp_resolve(uint32_t pc, uint32_t flags);

#endif
