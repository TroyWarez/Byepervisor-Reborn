#pragma once

#ifndef HOOKS_H_
#define HOOKS_H_

// golden
// 6/12/2018

#define GOLDHEN_SDK_CMD_VERSION            0
#define GOLDHEN_SDK_CMD_KLOG               1
#define GOLDHEN_SDK_CMD_JAILBREAK          2
#define GOLDHEN_SDK_CMD_UNJAILBREAK        3
#define GOLDHEN_SDK_CMD_PROCESS_INFO       4
#define GOLDHEN_SDK_CMD_PROCESS_RW         5
#define GOLDHEN_SDK_CMD_PROCESS_PRX_LOAD   6
#define GOLDHEN_SDK_CMD_PROCESS_PRX_UNLOAD 7

#define GOLDHEN_SDK_VERSION       0x00000100 // 1.00

#include <elf.h>
#include <stdint.h>
#include <sys/proc.h>
// void hook_trap_fatal(struct trapframe *tf);
static void install_syscall(uint32_t n, void *func);
static void *get_syscall(uint64_t n);

struct sys_sdk_cmd_args {
  uint64_t cmd;
  void *data;
};
int sys_sdk_cmd(struct thread *td, struct sys_sdk_cmd_args *uap);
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

#endif