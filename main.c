#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <sys/mman.h>

#include <ps5/kernel.h>
#include <sys/syscall.h>

#include "kdlsym.h"
#include "khook.h"
#include "resume_hook_1140.h"
//#include "hooks.h"
#include "util.h"
#include "paging.h"
#include "launcher.h"

#include "break_hv_payload/break_hv.h"

#define STATE_ARMED               0x4B484F4F4B454401ULL // 'KHOOKED.'
#define COOKIE_VAL                0xCAFE133741414141ULL
#define HOOK_CORE                 0
#define HOOK_IST                  6
#define CAVE_STATE_OFF            0x600
#define CAVE_SAVE_OFF             0x620
#define TSS_STRIDE                0x68
#define STARTUP_MP_PAYLOAD_PAGE   0x3FFFF000

#define HV_LOADER_PA_REGULAR      0x062800000
#define HV_LOADER_PA_PRO          0x8e0800000

uint64_t g_hv_base_pa;
int sceSystemStateMgrEnterStandby(void);

// Adjust these offsets to match your target kernel
#define OFFSET_TD_PROC      0x08
#define OFFSET_P_PID        0xBC
#define OFFSET_P_COMM       0x5DC
#define SYS_GET_APP_INFO    588

struct thread;

struct get_app_info_args {
    int32_t pid;
    void   *info;
};

typedef int (*sy_call_t)(struct thread *td, void *uap);

struct sysent {
    int32_t    sy_narg;
    sy_call_t  sy_call;
    uint16_t   sy_auevent;
    void      *sy_systrace_args_func;
    uint32_t   sy_entry;
    uint32_t   sy_return;
    uint32_t   sy_flags;
    uint32_t   sy_thrcnt;
};

static sy_call_t orig_get_app_info = NULL;

static int k_strcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) {
        a++;
        b++;
    }
    return *(const unsigned char *)a - *(const unsigned char *)b;
}

static int hook_get_app_info(struct thread *td, struct get_app_info_args *uap) {
    if (uap->pid == 0 && td != NULL) {
        uintptr_t proc = *(uintptr_t *)((uintptr_t)td + OFFSET_TD_PROC);
        if (proc != 0) {
            const char *p_comm = (const char *)(proc + OFFSET_P_COMM);
            if (k_strcmp(p_comm, "eboot.bin") == 0) {
                uap->pid = *(int32_t *)(proc + OFFSET_P_PID);
            }
        }
    }
    return orig_get_app_info(td, uap);
}

void install_get_app_info_hook(struct sysent *sysent_table) {
    if (orig_get_app_info != NULL) {
        return; // Already installed
    }
    orig_get_app_info = sysent_table[SYS_GET_APP_INFO].sy_call;
    sysent_table[SYS_GET_APP_INFO].sy_call = (sy_call_t)hook_get_app_info;
}

void uninstall_get_app_info_hook(struct sysent *sysent_table) {
    if (orig_get_app_info != NULL) {
        sysent_table[SYS_GET_APP_INFO].sy_call = orig_get_app_info;
        orig_get_app_info = NULL;
    }
}

static int install_test_hook(int core_id, uint64_t cave)
{
  khook_t    hook;
  kh_chain_t chain;
  uint8_t    chain_buf[0x400];
  int        ret;

  printf("[+] install_test_hook addr = %p\n", &install_test_hook);

  ret = kh_init(&hook, kread, kwrite, ktext(0), cave, HOOK_IST);
  if (ret) return ret;

  hook.tss_stride      = TSS_STRIDE;
  kh_set_tables(&hook, kdlsym(KERNEL_SYM_IDT_ARRAY), kdlsym(KERNEL_SYM_COMMON_TSS));
  kh_set_core(&hook, core_id);
  hook.oneshot   = 1;

  // kh_set_hook_target(&hook, kdlsym(KERNEL_SYM_SYS_GETUID) + 0xB);    // 8b4008             mov     eax, dword [rax+0x8]
  // kh_set_resume_rax(&hook, ktext(0x12F61C6));
  // kh_set_resume_skip(&hook, 3);
  // kh_set_resume_rip(&hook, kdlsym(KERNEL_SYM_SYS_GETUID) + 0xB + 3); // skip ^^^

  kh_set_hook_target(&hook, kdlsym(KERNEL_SYM_SYS_GETUID) + 0xE);       // 48898708040000     mov     qword [rdi+0x408], rax
  kh_set_resume_rax(&hook, 0x12345678);
  //kh_set_resume_skip(&hook, 7);
  //kh_set_resume_rip(&hook, kdlsym(KERNEL_SYM_SYS_GETUID) + 0xE + 7); // skip ^^^

  uint64_t oracle = kh_user_data_addr(&hook);
  kh_chain_init(&chain, chain_buf, sizeof chain_buf);
  kh_chain_store(&chain, oracle, COOKIE_VAL);

  ret = kh_install(&hook, &chain);
  if (ret) return ret;

  kh_trigger(&hook);

  kwrite64(cave + CAVE_SAVE_OFF + 0x00, hook.saved_gate_lo);
  kwrite64(cave + CAVE_SAVE_OFF + 0x08, hook.saved_gate_hi);
  kwrite64(cave + CAVE_SAVE_OFF + 0x10, hook.saved_ist);
  kwrite64(cave + CAVE_STATE_OFF, STATE_ARMED);
  return 0;
}

static int install_resume_hook(int core_id, uint64_t cave, uint64_t cr3)
{
  khook_t hook;
  kh_chain_t chain;
  uint8_t chain_buf[0x800];
  uint64_t set_rsi;
  uint64_t oracle;
  int ret;

  ret = kh_init(&hook, kread, kwrite, ktext(0), cave, HOOK_IST);
  if (ret) return ret;

  hook.tss_stride      = TSS_STRIDE;
  kh_set_tables(&hook, kdlsym(KERNEL_SYM_IDT_ARRAY), kdlsym(KERNEL_SYM_COMMON_TSS));
  kh_set_core(&hook, core_id);
  hook.oneshot   = 1;

  set_rsi = kdldmap(STARTUP_MP_PAYLOAD_PAGE); // our payload
  // set_rsi = ktext(0x269FB8); // original vector (13.60)

  printf("[+] install_resume_hook: setting hook target = 0x%lx (base: 0x%lx), set rsi=0x%lx\n", kdlsym(KERNEL_SYM_HV_MP_STARTUP_CALL), ktext(0), set_rsi);
  kh_set_hook_target(&hook, kdlsym(KERNEL_SYM_HV_MP_STARTUP_CALL));
  kh_set_resume_rsi(&hook, set_rsi);
  kh_set_resume_rdx(&hook, cr3);

  oracle = kh_user_data_addr(&hook);
  kh_chain_init(&chain, chain_buf, sizeof chain_buf);
  kh_chain_store(&chain, oracle, COOKIE_VAL);

  kh_chain_g(&chain, KERNEL_GADGET_POP_RDX);
  kh_chain_q(&chain, cr3);

  kh_chain_g(&chain, KERNEL_GADGET_POP_RCX);
  kh_chain_q(&chain, oracle + 0x08);
  kh_chain_g(&chain, KERNEL_GADGET_ST_RCX_RDX);

  kh_chain_memcpy(&chain, kdldmap(STARTUP_MP_PAYLOAD_PAGE), kdlsym(KERNEL_SYM_DATA_CAVE) + 0x1000, 0xF00);

  kh_chain_store(&chain, kdldmap(STARTUP_MP_PAYLOAD_PAGE + 0xF00), kdlsym(KERNEL_SYM_MP_STARTUP_INIT_VECTOR));
  kh_chain_store(&chain, kdldmap(STARTUP_MP_PAYLOAD_PAGE + 0xF08), kdldmap(0));
  kh_chain_store(&chain, kdldmap(STARTUP_MP_PAYLOAD_PAGE + 0xF10), oracle);

  // carveout addr
  if (g_hv_base_pa == HV_LOADER_PA_PRO)
    kh_chain_store(&chain, kdldmap(STARTUP_MP_PAYLOAD_PAGE + 0xF18), g_hv_base_pa - 0x800000);
  else
    kh_chain_store(&chain, kdldmap(STARTUP_MP_PAYLOAD_PAGE + 0xF18), g_hv_base_pa);

  kh_chain_store(&chain, kdldmap(STARTUP_MP_PAYLOAD_PAGE + 0xF20), g_hv_base_pa + rawoff(HV_SYM_HEAP_BASE));
  kh_chain_store(&chain, kdldmap(STARTUP_MP_PAYLOAD_PAGE + 0xF28), g_hv_base_pa + rawoff(HV_SYM_PCPUS));

  ret = kh_install(&hook, &chain);
  if (ret) return ret;

  kh_trigger(&hook);
  
  kwrite64(cave + CAVE_SAVE_OFF + 0x00, hook.saved_gate_lo);
  kwrite64(cave + CAVE_SAVE_OFF + 0x08, hook.saved_gate_hi);
  kwrite64(cave + CAVE_SAVE_OFF + 0x10, hook.saved_ist);
  kwrite64(cave + CAVE_STATE_OFF, STATE_ARMED);
  return 0;
}

static void uninstall_hook(int core_id, uint64_t cave)
{
  khook_t hook;
  kh_init(&hook, kread, kwrite, ktext(0), cave, HOOK_IST);
  kh_set_tables(&hook, kdlsym(KERNEL_SYM_IDT_ARRAY), kdlsym(KERNEL_SYM_COMMON_TSS));
  kh_set_core(&hook, core_id);
  hook.saved_gate_lo = kread64(cave + CAVE_SAVE_OFF + 0x00);
  hook.saved_gate_hi = kread64(cave + CAVE_SAVE_OFF + 0x08);
  hook.saved_ist     = kread64(cave + CAVE_SAVE_OFF + 0x10);
  hook.installed     = 1;
  kh_disarm(&hook);
  kh_restore(&hook);
  kwrite64(cave + CAVE_STATE_OFF, 0);
}

int main(void)
{
  uint32_t fw;
  uint64_t cave;
  uint64_t oracle;
  uint64_t kernel_pmap;
  uint64_t kernel_pm_cr3;
  uint64_t pml4e_addr;
  uint64_t pdpe_addr;
  uint64_t pte_addr;
  uint64_t pde_addr;
  uint64_t pml4e;
  uint64_t pdpe;
  uint64_t pde;
  uint64_t pte;
  uint64_t o;

  printf("[+] GoldHEN Plugin Patcher v1\n");

  // Do a quick firmware version detect, if we don't have offsets for it, goodbye!
  fw = kernel_get_fw_version();
  printf("[+] Detected firmware: %x.%x\n", (fw & 0xFF000000) >> 0x18, (fw & 0x00FF0000) >> 0x10);

  if (kdlsym(KERNEL_SYM_HV_MP_STARTUP_CALL) == 0) {
    printf("[!] Undetected firmware, exiting!\n");
    notifyf("[ERROR] GoldHEN Plugin Patcher\nFirmware is not supported :(\n");
  }

  // The hypervisor loader's base physical address changes depending on if its a regular or a pro unit
  int soc_id = sceKernelGetMainSocId();
  if (soc_id == 0x840fd0) {
    g_hv_base_pa = HV_LOADER_PA_PRO;
    printf("[+] Pro model detected, HV loader PA = 0x%lx\n", g_hv_base_pa);
    notifyf("GoldHEN Plugin Patcher\nDetected pro model (0x%x)\n", soc_id);
  } else {
    g_hv_base_pa = HV_LOADER_PA_REGULAR;
    printf("[+] Regular model detected, HV loader PA = 0x%lx\n", g_hv_base_pa);
    notifyf("GoldHEN Plugin Patcher\nDetected regular model (0x%x)\n", soc_id);
  }

  // We need system ucred to pin to core 0
  kernel_set_ucred_authid(getpid(), 0x4800000000000007);

  cave   = kdlsym(KERNEL_SYM_DATA_CAVE);
  oracle = cave + KH_OFF_USER;

  pin_to_core(HOOK_CORE);

  // This is so we can send the same payload after resume to experiment with post-HV hax (or not if we want to debug the resume payload)
#define DEBUG_MP_STARTUP_PAYLOAD 0
#if DEBUG_MP_STARTUP_PAYLOAD == 0
  if (kread64(oracle) != 0) {
    //notifyf("GoldHEN Plugin Patcher has already patched the system!\n", soc_id);
    //install_syscall_hooks();
#ifdef BIG_APP_TITLE_ID
    int status = launchBigApp(BIG_APP_TITLE_ID);
    if( status != 0) {
      notifyf("[+] Failed to launch \"%s\"\n Returned status: %d", BIG_APP_TITLE_ID, status);
      return -1;
    }
#endif
    return 0;
  }
#endif

#if defined(KHOOK_TEST)
  int ret;

  ret = install_test_hook(HOOK_CORE, cave);
  printf("installed test khook = %d\n", ret);

  printf("1\n");
  sceKernelSleep(1);

  kwrite64(oracle, 0);
  printf("2\n");
  sceKernelSleep(1);

  pin_to_core(HOOK_CORE);
  printf("core = %d\n", get_cpu_core());

  ret = syscall(SYS_getuid);

  o = kread64(oracle);
  printf("test khook oracle=0x%lx (ret = 0x%x)\n", o, ret);
  kwrite64(oracle, 0);
  sceKernelSleep(1);

  ret = syscall(SYS_getuid);

  o = kread64(oracle);
  printf("test khook oracle=0x%lx (ret = 0x%x)\n", o, ret);

  sceKernelSleep(1);

  uninstall_hook(HOOK_CORE, cave);
  notifyf("uninstalled test khook\n");
  return 0;

#else // !KHOOK_TEST

  int use_isolated = ((fw & 0xFFFF0000) == 0x11400000 || (fw & 0xFFFF0000) == 0x11000000);

  // Make the physical region executable in guest page tables
  kernel_pmap   = kdlsym(KERNEL_SYM_PMAP_STORE);
  kernel_pm_cr3 = kread64(kernel_pmap + 0x28);

  pml4e_addr = find_pml4e(kernel_pmap, kdldmap(STARTUP_MP_PAYLOAD_PAGE), &pml4e);
  CLEAR_PDE_BIT(pml4e, EXECUTE_DISABLE);
  kwrite64(pml4e_addr, pml4e);

  pdpe_addr = find_pdpe(kernel_pmap, kdldmap(STARTUP_MP_PAYLOAD_PAGE), &pdpe);
  CLEAR_PDE_BIT(pdpe, EXECUTE_DISABLE);
  kwrite64(pdpe_addr, pdpe);

  if (PDE_FIELD(pdpe, PS) != 1) {
    pde_addr = find_pde(kernel_pmap, kdldmap(STARTUP_MP_PAYLOAD_PAGE), &pde);
    CLEAR_PDE_BIT(pde, EXECUTE_DISABLE);
    kwrite64(pde_addr, pde);

    if (PDE_FIELD(pde, PS) != 1) {
      pte_addr = find_pte(kernel_pmap, kdldmap(STARTUP_MP_PAYLOAD_PAGE), &pte);
      CLEAR_PDE_BIT(pte, EXECUTE_DISABLE);
      kwrite64(pte_addr, pte);
    }
  }

  // Disable xotext + enable write on kernel .text pages
  printf("[+] Disabling xotext + enabling write...\n");
  for (uint64_t addr = ktext(0); addr < KERNEL_ADDRESS_DATA_BASE; addr += 0x1000) {
    pde_addr = find_pde(kernel_pmap, addr, &pde);
    if (pde_addr != 0xFFFFFFFFFFFFFFFFull) {
      CLEAR_PDE_BIT(pde, XOTEXT);
      SET_PDE_BIT(pde, RW);
      kwrite64(pde_addr, pde);
    }

    pte_addr = find_pte(kernel_pmap, addr, &pte);
    if (pte_addr != 0xFFFFFFFFFFFFFFFFull) {
      CLEAR_PDE_BIT(pte, XOTEXT);
      SET_PDE_BIT(pte, RW);
      kwrite64(pte_addr, pte);
    }
  }

  if (use_isolated) {
    // Install isolated resume hook (avoids POP_R8/STORE_RCX_R8/OR_RCX_EAX)
    printf("[+] Installing resume hook (11.X0 isolated path)...\n");
    if (!resume_hook_1140_is_armed(cave)) {
      int r = resume_hook_1140_arm(cave, kernel_pm_cr3, g_hv_base_pa,
                                   break_hv, break_hv_len);
      if (r) {
        printf("[!] Failed to install resume hook: %d\n", r);
        notifyf("[ERROR] GoldHEN Plugin Patcher\nResume hook install failed: %d", r);
        return r;
      }

      printf("[+] Resume hook armed, enter rest mode and resume!\n");
      notifyf("GoldHEN Plugin Patcher\nEntering rest mode in 3 seconds...\n");
      sleep(3);
      sceSystemStateMgrEnterStandby();
    } else {
      printf("[+] Resume hook already armed (state survived)\n");
    }

    // Poll for resume and hook trigger (AP payload writes MARK_ENTERED/MARK_DONE)
    for (;;) {
      pin_to_core(HOOK_CORE);

      uint64_t entered = kread64(oracle);
      uint64_t done = kread64(oracle + 24);
      if (entered == RESUME_1140_MARK_ENTERED && done == RESUME_1140_MARK_DONE) {
        uint64_t stash = cave + RESUME_1140_STASH_OFF;
        uint64_t ap_error = kread64(stash);
        uint64_t written = kread64(stash + 0x40);
        uint64_t verified = kread64(stash + 0x48);

        printf("[+] AP payload completed: error=%lu written=%lu verified=%lu\n",
               (unsigned long)ap_error, (unsigned long)written,
               (unsigned long)verified);

        if (ap_error == 0 && written == 16 && verified == 16) {
          notifyf("GoldHEN Plugin Patcher\nHypervisor defeated! 16/16 VMCBs patched");
        } else {
          notifyf("GoldHEN Plugin Patcher\nAP payload error=%lu w=%lu v=%lu",
                  (unsigned long)ap_error, (unsigned long)written,
                  (unsigned long)verified);
        }

        printf("[+] Cleaning up resume hook\n");
        resume_hook_1140_cleanup(cave);
        sleep(3);
        if(launch_elf_from_file(KSTUFF_LITE_ELF_PATH) != 0) {
          printf("[!] Failed to launch K-Stuff-lite ELF\n");
          notifyf("[ERROR] GoldHEN Plugin Patcher\nCould not launch K-Stuff-lite ELF file in '%s'\nDoes the file exist?", KSTUFF_LITE_ELF_PATH);
          return -1;
        }
        //install_syscall_hooks();
        #ifdef BIG_APP_TITLE_ID
        sleep(3);
            int status = launchBigApp(BIG_APP_TITLE_ID);
            if( status != 0) {
              notifyf("[+] Failed to launch \"%s\"\n Returned status: %d", BIG_APP_TITLE_ID, status);
              return -1;
            }
        #endif
        notifyf("K-Stuff-lite launched, enjoy!\n");
        return 0;
      } else if (entered != 0) {
        printf("[!] AP payload partial: entered=0x%lx done=0x%lx\n",
               (unsigned long)entered, (unsigned long)done);
      }

      sceKernelSleep(5);
    }
  } else {
    // Copy our payload that runs from startup_mp into kernel cave
    kwrite(kdlsym(KERNEL_SYM_DATA_CAVE) + 0x1000, break_hv, break_hv_len);

    // Install hook on startup_mp hypercall
    printf("[+] Installing hook...\n");
    if (kread64(cave + CAVE_STATE_OFF) != STATE_ARMED) {
      int r = install_resume_hook(HOOK_CORE, cave, kernel_pm_cr3);
      if (r) {
        printf("[!] Failed to install hook (likely too large)\n");
        notifyf("[ERROR] GoldHEN Plugin Patcher\nHook install failed :(");
        return r;
      }

      printf("[+] Hook installed, enter sleep and resume!\n");
      notifyf("GoldHEN Plugin Patcher\nEntering rest mode in 3 seconds...\n");
      sleep(3);
      sceSystemStateMgrEnterStandby();
    } else {
      printf("khook: hook already ARMED (state survived)\n");
    }

    // Poll for resume and hook trigger
    for (;;) {
      pin_to_core(HOOK_CORE);

      o = kread64(oracle);
      if (o != 0) {
        notifyf("GoldHEN Plugin Patcher\nWelcome back, hypervisor is defeated!\nCookie? 0x%lx", o);

        printf("[+] Uninstalling hook\n");
        uninstall_hook(HOOK_CORE, cave);
        sleep(3);
        if(launch_elf_from_file(KSTUFF_LITE_ELF_PATH) != 0) {
          printf("[!] Failed to launch K-Stuff-lite ELF\n");
          notifyf("[ERROR] GoldHEN Plugin Patcher\nCould not launch K-Stuff-lite ELF file in '%s'\nDoes the file exist?", KSTUFF_LITE_ELF_PATH);
          return -1;
        }
        //install_syscall_hooks();
        #ifdef BIG_APP_TITLE_ID
        sleep(3);
        int status = launchBigApp(BIG_APP_TITLE_ID);
        if( status != 0) {
              notifyf("[+] Failed to launch \"%s\"\n Returned status: %d", BIG_APP_TITLE_ID, status);
            return -1;
        }
        #endif
        notifyf("K-Stuff-lite launched, enjoy!\n");
        return 0;
      }

      sceKernelSleep(5);
    }
  }
  return 0;
#endif
}
