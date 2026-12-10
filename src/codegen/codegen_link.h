#ifndef _CODEGEN_LINK_H_
#define _CODEGEN_LINK_H_

#ifdef CODEGEN_BACKEND_HAS_BLOCK_LINK

/*Block linking. A block that ends normally branches to a shared routine
  with the exit's own slot in the return register (x0 on arm64, RAX on
  x86-64). If cpu_state.pc and the CS base match the slot, the routine repeats, inline,
  every check exec386_dynarec() and exec386_dynarec_dyn() would make between
  this block and the next one, and if they all pass it does their stores and
  jumps to the next block's link entry, skipping its register saves.
  Anything else returns to C as before, still returning the slots
  (codegen_exit_rout returns NULL).

  A slot never needs cutting to stay correct: it is checked on every use,
  and link_gen changes whenever the target block is freed, recompiled or has
  any field below changed.*/

/*Three per block, one each for its end and two mid-block exits; a fourth
  exit shares the first.*/
#define CODEGEN_LINK_SLOTS 3

/*No codegen_link_epoch is this, nor 0*/
#    define CODEGEN_LINK_EPOCH_NONE 0xffffffff

typedef struct codegen_link_slot_t {
    uint32_t     exit_pc;     /*cpu_state.pc at the exit*/
    uint32_t     exit_cs;     /*CS base at the exit*/
    uint8_t     *entry;       /*Link entry of the target; NULL = empty slot*/
    codeblock_t *block;       /*Target block*/
    uint32_t     gen;         /*block->link_gen when the slot was filled*/
#    if defined(__aarch64__) || defined(_M_ARM64)
    /*Laid out for the arm64 routine's short way, which compares gen and run
      as one word with the target's link_gen, used and runs_left, and epoch
      and state as one with cpu_state.link_epoch and link_state*/
    uint32_t run;   /*1: used 1 and runs_left 0*/
    uint32_t epoch; /*codegen_link_epoch when the record last passed every
                      check, CODEGEN_LINK_EPOCH_NONE = never*/
    uint32_t state; /*cpu_cur_status after the FPU refresh, (cpu_state.npxc
                      & 0x0f00) << 16 and cr0 & 0xc0000000 (CD can only be
                      clear here)*/
#    else
    uint16_t     status;      /*cpu_cur_status after the FPU refresh*/
    uint16_t     npxc;        /*cpu_state.npxc & 0x0f00*/
    uint32_t     cr0_bits;    /*cr0 & 0xc0000000 (CD can only be clear here)*/
    uint32_t     epoch;       /*codegen_link_epoch when the record last passed every
                                check, CODEGEN_LINK_EPOCH_NONE = never*/
#    endif
    uint32_t     phys_page;   /*get_phys(virt) & ~0xfff*/
    uint32_t     rammask;     /*rammask, compared when paging is off*/
    uintptr_t   *xlat;        /*&readlookup2[virt >> 12], compared when paging is on*/
    uintptr_t    xlat_val;    /*readlookup2[virt >> 12], never (int)-1*/
    uint8_t    **mem_exec;    /*&_mem_exec[phys >> MEM_GRANULARITY_BITS]*/
    uint32_t    *hash;        /*&codeblock_hash[HASH(phys)]*/
#if defined(__aarch64__) || defined(_M_ARM64)
    /*Fits 16 bits there (BLOCK_SIZE 0x10000); the arm64 routine loads it with
      the three fields after it as one word*/
    uint16_t     block_nr;    /*get_block_nr(block)*/
#else
    uint32_t     block_nr;    /*get_block_nr(block)*/
#endif
    uint8_t      top_mask;    /*7 if the block has a static TOP, otherwise 0*/
    uint8_t      top;         /*block->TOP if top_mask is 7, otherwise 0*/
    uint8_t      two_page;    /*1 if block->page_mask2 is set*/
#    if defined(__aarch64__) || defined(_M_ARM64)
    /*The short way tests neither a second page nor an entry check's dirty
      words, so a record whose target has either never gets an epoch*/
    uint8_t no_short;
#    endif
#    if defined(CODEGEN_BACKEND_HAS_LINK_SETS) && (defined(__aarch64__) || defined(_M_ARM64))
    /*In the padding of the word block_nr starts, which the routine's hit
      path tests only below bit 33. Every slot record of a set holds the
      set's number, so a record keeps it right wherever it is copied. There
      is no room for it on x86-64, whose routine reads
      codegen_link_site_set.*/
    uint16_t     set;         /*the exit's set in codegen_link_sets, 0 = none*/
#endif
    uint64_t     page_mask;   /*block->page_mask*/
    uint64_t    *dirty_mask;  /*block->dirty_mask*/
} codegen_link_slot_t;

/*Loop-top state of exec386_dynarec(), stored by the link routine.*/
extern int32_t  cycles_old;
extern uint64_t tsc_old;

/*Indexed by the number of the block whose exit uses them.*/
extern codegen_link_slot_t codegen_link_slots[BLOCK_SIZE][CODEGEN_LINK_SLOTS];

#ifdef CODEGEN_BACKEND_HAS_LINK_SETS
/*A slot whose target changed more than once gets a set holding the three
  records it held most recently before its current one. After a key
  mismatch the routine looks for the target there and, if it is found,
  swaps that record with the slot's and goes on with the same checks; the
  slot holds the target its exit last went to other than through the link
  cache, so a set changes nothing for an exit that matches the slot. Records are only ever made by
  codegen_link_patch() and copied whole, and none of their fields depends on
  where they sit.*/
#    define CODEGEN_LINK_SETS 16384

typedef struct codegen_link_set_t {
    uint8_t             order;   /*codegen_link_set_mtf state*/
    uint8_t             pad[7];
    codegen_link_slot_t e[3];
} codegen_link_set_t;

/*Number 0 is never used*/
extern codegen_link_set_t codegen_link_sets[CODEGEN_LINK_SETS];
/*[order][n]: order after e[n] was used*/
extern const uint8_t codegen_link_set_mtf[6][4];

/*Per slot, indexed as codegen_link_slots[0][]: 0 = its target has not
  changed since it was emptied, CODEGEN_LINK_SET_ONE = once, otherwise the
  number of its set. A target that changes once, and then stays, gets no
  set.*/
#    define CODEGEN_LINK_SET_ONE 0xffff
extern uint16_t codegen_link_site_set[BLOCK_SIZE * CODEGEN_LINK_SLOTS];
#endif

#ifdef CODEGEN_BACKEND_HAS_LINK_CACHE
/*A copy of every record codegen_link_patch() makes, at the hash of its
  target's cs + pc, tried after the slot and its set: an exit with more
  targets than those hold (a switch's jump, a return) still links. The
  routine reads a record here in place; none is copied back to a slot.*/
#    define CODEGEN_LINK_CACHE            1024
#    define CODEGEN_LINK_CACHE_HASH(virt) (((virt) + ((virt) >> 10)) & (CODEGEN_LINK_CACHE - 1))
extern codegen_link_slot_t codegen_link_cache[CODEGEN_LINK_CACHE];
#endif

#ifdef CODEGEN_BACKEND_HAS_LINK_CHAIN
/*A chain. An exit whose pc is the same every time it leaves, for a block on
  the first page of its own, calls a routine of a few tests with its chain
  in place of the link routine with its slot. The tests are of what the
  link routine's short way tests that can fail on such an exit: no C since
  a record last passed every check (cpu_state.link_epoch), cycles above
  cpu_state.link_cycles_min, no interrupt waiting, and the target's code
  bytes not written. The rest cannot: its pc and CS are the ones the chain
  was made for, its target is the block that was at them then as long as
  codegen_link_block_changed() has not cut the chain, and its page is
  translated as when the exit's own block was entered. A test failing, the
  routine goes on into the link routine with the exit's slot. A target
  with a static TOP, or with code in a second chunk of the page, is entered
  at its chain entry, which tests those. One with code on a second page is
  left to the routine, as is one not marked run or with runs still to count,
  which the routine marks and counts.*/
typedef struct codegen_link_chain_t {
    uint8_t                    *entry;      /*Where to enter the target*/
    uint64_t                   *dirty_mask; /*Its first chunk's dirty word; a word of ones while there is no target*/
    uint64_t                    page_mask;  /*Its page_mask; ones while there is no target*/
    struct codegen_link_slot_t *slot;       /*The exit's slot*/
} codegen_link_chain_t;

/*Exits of a block that can chain, in the order compiled: more than have a
  slot of their own (exit n uses slot n % CODEGEN_LINK_SLOTS)*/
#    define CODEGEN_LINK_CHAIN_SITES 6

extern codegen_link_chain_t codegen_link_chain[BLOCK_SIZE * CODEGEN_LINK_CHAIN_SITES];
/*Chains made*/
extern uint64_t codegen_link_chains;
/*The dirty word of a block's second chunk of code where a chain entry can
  test it: on the block's own page, which is translated as the first is*/
extern uint64_t *codegen_link_chain_dirty2(const codeblock_t *block);
/*The backend, as it compiles a block: exit number site of the block leaves
  by its chain, always with pc in cpu_state.pc*/
extern void codegen_link_chain_site(int site, uint32_t pc);
/*And: the block has a chain entry at entry, which tests dirty_mask2 against
  the block's page_mask2 if that is set, and TOP if the block's is static*/
extern void codegen_link_chain_entry(uint8_t *entry, uint64_t *dirty_mask2, uint64_t page_mask2);
#endif

/*Byte offset of the link entry from &block->data[BLOCK_START]: the first
  instruction after the prologue's register saves (and on arm64 after its
  load of &cpu_state too, which the block that links holds already).*/
#if defined(__aarch64__) || defined(_M_ARM64)
extern int codegen_link_entry_offset;
#    define CODEGEN_LINK_ENTRY_OFFSET codegen_link_entry_offset
#elif defined(_WIN64)
/*Eight pushes, the frame and the XMM6/XMM7 saves*/
#    define CODEGEN_LINK_ENTRY_OFFSET 28
#else
/*Six pushes and the frame*/
#    define CODEGEN_LINK_ENTRY_OFFSET 14
#endif

/*Exits the link routine sent back to the C loop, counted as each one is
  patched.*/
extern uint64_t codegen_link_misses;

/*Fill a slot of the pair the previous block returned, for the block about
  to run at cs:pc from physical address phys. Does nothing if the block or
  the state does not qualify.*/
extern void codegen_link_patch(codegen_link_slot_t *from, codeblock_t *block, uint32_t phys);
/*Give a block a new link_gen, so no slot links to it any more.*/
extern void codegen_link_block_changed(codeblock_t *block);
/*Empty every slot.*/
extern void codegen_link_reset(void);

#endif

#endif
