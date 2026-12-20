#pragma once

#ifndef HOOKS_H_
#define HOOKS_H_

// golden
// 6/12/2018

#include <elf.h>
#include <stdint.h>
// void hook_trap_fatal(struct trapframe *tf);
static void install_syscall(uint32_t n, void *func);
static void *get_syscall(uint64_t n);
void install_syscall_hooks(void);

struct dynlib_load_prx_args {
  const char *prx_path;
  int flags;
  int *handle_out;
  uint64_t unk;
};

struct dynlib_dlsym_args {
  int module;
  const char *symbol;
  uintptr_t *symbol_ptr;
};

struct thread;

//typedef int (*sy_call_t)(struct thread *td, void *uap);

#endif