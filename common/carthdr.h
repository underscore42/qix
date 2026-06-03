#ifndef CARTHDR_H
#define CARTHDR_H
#include "ngpc.h"
typedef void (*FuncPtr)(void);
#ifdef CARTHDR_IMPL
extern void main(void);
const char Licensed[28]  = " LICENSED BY SNK CORPORATION";
const FuncPtr ptr        = main;
const short CartID       = 0x0000;
const short System       = 0x0010;  /* 0x00=version, 0x10=K2GE colour mode */
const char CartTitle[12] = "QIX         ";
const long Reserved[4]   = {0,0,0,0};
#endif
#endif
