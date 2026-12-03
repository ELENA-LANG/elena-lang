// !! NOTE : R15 register must be preserved

// ; --- Predefined References  --
define GC_ALLOC	            10002h
define VEH_HANDLER          10003h
define GC_COLLECT	    10004h
define GC_ALLOCPERM	    10005h
define PREPARE	            10006h
define THREAD_WAIT          10007h
define THREAD_MARK          10008h

define CORE_TOC             20001h
define SYSTEM_ENV           20002h
define CORE_GC_TABLE        20003h
define CORE_MATH_TABLE      20004h
define CORE_SINGLE_CONTENT  2000Bh
define VOID           	    2000Dh
define VOIDPTR              2000Eh
define CORE_THREAD_TABLE    2000Fh

define ACTION_ORDER              9
define ACTION_MASK            1E0h
define ARG_MASK               01Fh
define ARG_ACTION_MASK        1DFh

// ; --- Object header fields ---
define elSizeOffset          0004h
define elVMTOffset           0010h 
define elObjectOffset        0010h

// ; --- VMT header fields ---
define elVMTSizeOffset       0008h
define elVMTFlagOffset       0018h
define elPackageOffset       0020h

// ; --- GC TABLE OFFSETS ---
define gc_header             0000h
define gc_start              0008h
define gc_yg_start           0010h
define gc_yg_current         0018h
define gc_yg_end             0020h
define gc_mg_start           0038h
define gc_mg_current         0040h
define gc_end                0048h
define gc_mg_wbar            0050h
define gc_perm_start         0058h 
define gc_perm_end           0060h 
define gc_perm_current       0068h 

define et_current            0008h
define tt_stack_frame        0010h
define tt_stack_root         0028h

define es_prev_struct        0000h
define es_catch_addr         0008h
define es_catch_level        0010h
define es_catch_frame        0018h

// ; --- Page Size ----
define page_ceil               2Fh
define page_mask        0FFFFFFE0h
define page_size_order          5h
define struct_mask       40000000h
define struct_mask_inv   3FFFFFFFh

// ; --- System Core Preloaded Routines --

structure % CORE_TOC

  dq 0         // ; reserved

end

structure % CORE_MATH_TABLE

  dq 0         // ; reserved

end
 
structure % CORE_SINGLE_CONTENT

  dq 0 // ; et_crtitical_handler   ; +x00   - pointer to ELENA exception handler
  dq 0 // ; et_current             ; +x08   - pointer to the current exception struct
  dq 0 // ; tt_stack_frame         ; +x10   - pointer to the stack frame
  dq 0 // ; reserved
  dq 0 // ; reserved
  dq 0 // ; tt_stack_root

end
 
structure % CORE_THREAD_TABLE

  // ; dummy for STA

end

structure %CORE_GC_TABLE

  dq 0 // ; gc_header             : +00h
  dq 0 // ; gc_start              : +08h
  dq 0 // ; gc_yg_start           : +10h
  dq 0 // ; gc_yg_current         : +18h
  dq 0 // ; gc_yg_end             : +20h
  dq 0 // ; gc_shadow             : +28h
  dq 0 // ; gc_shadow_end         : +30h
  dq 0 // ; gc_mg_start           : +38h
  dq 0 // ; gc_mg_current         : +40h
  dq 0 // ; gc_end                : +48h
  dq 0 // ; gc_mg_wbar            : +50h

  dq 0 // ; gc_perm_start         : +58h 
  dq 0 // ; gc_perm_end           : +60h 
  dq 0 // ; gc_perm_current       : +68h 

  dq 0 // ; reserved              : +70h 
  dq 0 // ; reserved              : +78h 
  dq 0 // ; gc_queue_sem          : +80h 

end

// ; NOTE : the table is tailed with GCMGSize,GCYGSize and MaxThread fields
structure %SYSTEM_ENV

  dq 0
  dq 0
  dq data : %CORE_GC_TABLE
  dq data : %CORE_SINGLE_CONTENT
  dq 0
  dq 0
  dq code : %VEH_HANDLER
  // ; dd GCMGSize
  // ; dd GCYGSize
  // ; dd ThreadCounter

end

structure %VOID

  dq 0
  dq 0  // ; a reference to the super class class
  dq 0
  dq 0  
  dq 0

end

structure %VOIDPTR

  dq rdata : %VOID + elPackageOffset
  dq 0
  dq 0

end

// ; --- GC_ALLOC ---
// ; in: rcx - size ; out: ebx - created object
// ; note for linux - there is a separate copy
inline % GC_ALLOC

  mov  rax, [data : %CORE_GC_TABLE + gc_yg_current]
  mov  r12, [data : %CORE_GC_TABLE + gc_yg_end]
  add  rcx, rax
  cmp  rcx, r12
  jae  short labYGCollect
  mov  [data : %CORE_GC_TABLE + gc_yg_current], rcx
  lea  rbx, [rax + elObjectOffset]
  ret

labYGCollect:
  // ; save registers
  sub  rcx, rax
  xor  edx, edx

  // ; system 1 / 2 call GC_COLLECT directly, without the return address this path
  // ; adds, so pad here to make both enter with the same alignment.
  // ; it has to be nil - this range is scanned for roots
  xor  eax, eax
  push rax

  call %GC_COLLECT

  pop  rax
  ret

end

// ; --- GC_COLLECT ---
// ; in: ecx - size, edx - 1 - full collect, 0 - normal one
inline % GC_COLLECT

  push r10
  push r11
  push rbp

  // ; lock frame
  mov  [data : %CORE_SINGLE_CONTENT + tt_stack_frame], rsp

  push rdx
  push rcx

  // ; create set of roots
  mov  rbp, rsp
  xor  ecx, ecx
  push rcx        // ; reserve place 
  push rcx        
  push rcx
  push rcx

  // ;   save static roots
  mov  rax, rdata : %SYSTEM_ENV
  mov  rsi, stat : %0
  mov  ecx, dword ptr [rax]
  shl  ecx, 3
  push rsi
  push rcx

  // ; save perm roots
  mov  rsi, [data : %CORE_GC_TABLE + gc_perm_start]
  mov  rcx, [data : %CORE_GC_TABLE + gc_perm_current]
  sub  rcx, rsi
  push rsi
  push rcx

  // ;   collect frames
  mov  rax, [data : %CORE_SINGLE_CONTENT + tt_stack_frame]  
  mov  rcx, rax

labYGNextFrame:
  mov  rsi, rax
  mov  rax, [rsi]
  test rax, rax
  jnz  short labYGNextFrame

  push rcx
  sub  rcx, rsi
  neg  rcx
  push rcx  

  mov  rax, [rsi + 8]
  test rax, rax
  mov  rcx, rax
  jnz  short labYGNextFrame

  mov [rbp-8], rsp      // ; save position for roots

#if _WIN

  mov  r8,  [rbp+8]
  mov  rdx, [rbp]
  mov  rcx, rsp

#elif (_LNX || _FREEBSD)

  mov  rdx, [rbp+8]
  mov  rsi, [rbp]
  mov  rdi, rsp

#endif

  // ; restore frame to correctly display a call stack
  mov  rax, rbp
  mov  rbp, [rax+16]

  // ; call GC routine
  sub  rsp, 30h
  mov  [rsp+28h], rax
  call extern "$rt.CollectGCLA"

  mov  rbp, [rsp+28h]
  add  rsp, 30h
  mov  rbx, rax

  mov  rsp, rbp 
  pop  rcx
  pop  rdx
  pop  rbp
  pop  r11
  pop  r10

  ret

end

// ; --- GC_ALLOCPERM ---
// ; in: rcx - size ; out: ebx - created object
// ; note for linux - there is a separate copy
inline % GC_ALLOCPERM

  mov  rax, [data : %CORE_GC_TABLE + gc_perm_current]
  mov  r12, [data : %CORE_GC_TABLE + gc_perm_end]
  add  rcx, rax
  cmp  rcx, r12
  jae  short labPERMCollect
  mov  [data : %CORE_GC_TABLE + gc_perm_current], rcx
  lea  rbx, [rax + elObjectOffset]
  ret

labPERMCollect:
  // ; save registers
  sub  rcx, rax
  push rbp
  push r10
  push r11

  // ; lock frame
  mov  [data : %CORE_SINGLE_CONTENT + tt_stack_frame], rsp

#if (_LNX || _FREEBSD)

  // ; the first argument goes in rdi under the System V ABI
  mov  rdi, rcx

#endif

  // ; call GC routine
  sub  rsp, 30h
  mov  [rsp+28h], rcx
  call extern "$rt.CollectPermGCLA"

  add  rsp, 30h
  mov  rbx, rax

  pop  r11
  pop  r10
  pop  rbp

  ret

end

procedure %PREPARE

#if (_LNX || _FREEBSD)

  mov  rdi, rax
  call extern "$rt.PrepareLA"

#endif

  ret

end

procedure %THREAD_WAIT

end

procedure % THREAD_MARK

end

// ; ==== Command Set ==

// ; snop
inline % 2

end

// ; redirect
inline % 03h // (rbx - object, rdx - message, r10 - arg0, r11 - arg1)

  mov  r14, [rbx - elVMTOffset]
  xor  ecx, ecx
  mov  rsi, qword ptr[r14 - elVMTSizeOffset]

labSplit:
  test esi, esi
  jz   short labEnd

labStart:
  shr   esi, 1
  lea   r13, [rsi*2]
  setnc cl
  cmp   rdx, [r14+r13*8]
  je    short labFound
  lea   r8, [r14+r13*8]
  jb    short labSplit
  lea   r14, [r8+16]
  sub   esi, ecx
  jmp   labSplit
  nop
  nop
labFound:
  jmp   [r14+r13*8+8]

labEnd:
                               
end

// ; quit
inline %4

  ret

end

// ; movenv
inline %5

  mov  rdx, rdata64 : %SYSTEM_ENV

end

// ; load
inline %6

  movsxd  rdx, dword ptr [rbx]

end

// ; len
inline %7

  mov  edx, struct_mask_inv
  mov  rcx, [rbx-elSizeOffset]
  and  rdx, rcx
  shr  edx, 3

end

// ; class
inline %8

  mov rbx, [rbx - elVMTOffset] 

end

// ; save
inline %9

  mov  dword ptr [rbx], edx

end

// ; throw
inline %0Ah

  mov  rax, [data : %CORE_SINGLE_CONTENT + et_current]
  jmp  [rax + es_catch_addr]

end

// ; unhook
inline %0Bh

  mov  rdi, [data : %CORE_SINGLE_CONTENT + et_current]

  mov  rax, [rdi + es_prev_struct]
  mov  rbp, [rdi + es_catch_frame]
  mov  rsp, [rdi + es_catch_level]

  mov  [data : %CORE_SINGLE_CONTENT + et_current], rax

end

// ; loadv
inline % 0Ch

  and  edx, ARG_MASK
  mov  ecx, dword ptr [rbx]
  and  ecx, ~ARG_MASK
  or   edx, ecx

end

// ; xcmp
inline % 0Dh

  mov  ecx, dword ptr [rbx]
  cmp  edx, ecx 

end

// ; bload
inline %0Eh

  mov  edx, dword ptr [ebx]
  and  edx, 0FFh 

end

// ; wload
inline %0Fh

  mov  eax, dword ptr [ebx]
  cwde
  mov  edx, eax

end

// ; exclude
inline % 10h

  mov  rax, [data : %CORE_SINGLE_CONTENT + tt_stack_frame]
  push rax 
  push rbp     
  mov  [data : %CORE_SINGLE_CONTENT + tt_stack_frame], rsp

end

// ; include
inline % 11h

  mov  rax, [rsp + 8]
  add  rsp, 10h
  mov  [data : %CORE_SINGLE_CONTENT + tt_stack_frame], rax

end

// ; assign
inline %12h

  mov  rax, rbx

  // calculate write-barrier address
  mov  rcx, [data : %CORE_GC_TABLE + gc_header]
  sub  rax, [data : %CORE_GC_TABLE + gc_start]
  shr  rax, page_size_order
  mov  [rbx + rdx*8], r10
  mov  byte ptr [rax + rcx], 1  

end

// ; movfrm
inline %13h

  mov  rdx, rbp

end

// ; loads
inline % 14h

  mov    edx, dword ptr [rbx]
  shr    edx, ACTION_ORDER
  mov    rax, mdata : %0
  lea    rsi, [rdx*8]
  mov    ecx, dword ptr [rax + rsi * 2]
  test   ecx, ecx
  cmovnz edx, ecx
  shl    edx, ACTION_ORDER

end

// ; mlen
inline % 15h

  and   edx, ARG_MASK

end

// ; dalloc
inline %16h

  lea  rax, [rdx*8]
  add  eax, 8
  and  eax, 0FFFFFFF0h

  sub  rsp, rax
  mov  rcx, rdx
  xor  rax, rax
  mov  rdi, rsp
  rep  stos

end

// ; tststck
inline %17h

  xor  ecx, ecx
  mov  rax,[data : %CORE_SINGLE_CONTENT + tt_stack_root]
  cmp  rbx, rsp
  setl cl
  cmp  rbx, rax
  setg ch
  test ecx, ecx

end

// ; dtrans
inline %18h

  mov  rsi, r10
  mov  rcx, rdx
  mov  rdi, rbx
  rep  movsq

end

// ; xassign
inline %19h

  mov  [rbx + rdx*8], r10

end

// ; lload
inline %1Ah

  mov  rdx, [rbx]

end

// ; convl
inline %1Bh

  movsxd rdx, edx

end

// ; xlcmp
inline % 1Ch

  cmp  [rbx], rdx

end

// ; xload
inline %1Dh

  lea  rax, [rbx+rdx]
  mov  edx, dword ptr [rax]

end

// ; xlload
inline %1Eh

  lea  rax, [rbx+rdx]
  mov  rdx, qword ptr [rax]

end

// ; lneg
inline % 1Fh

   neg    rdx

end

// ; coalesce
inline % 20h

   test  rbx, rbx 
   cmovz rbx, r10

end

// ; not
inline % 21h

   not    rdx

end

// ; neg
inline % 22h

   neg    rdx

end

// ; bread
inline %23h

  mov  rsi, r10  
  xor  rax, rax
  mov  al, byte ptr [rsi+rdx]
  mov  [rbx], rax

end

// ; lsave
inline %24h

  mov  qword ptr [rbx], rdx

end

// ; fsave
inline %25h

  push rdx
  fild dword ptr [rsp]
  fstp qword ptr [rbx]
  add  rsp, 8

end

// ; alt fsave
inline %825h

  push rdx
  fild dword ptr [rsp]
  fstp dword ptr [rbx]
  add  rsp, 8

end

// ; wread
inline %26h

  mov  rsi, r10  
  xor  rax, rax
  mov  ax, word ptr [rsi+rdx*2]
  mov  [rbx], rax

end

// ; xjump
inline %027h

  jmp rbx

end

// ; bcopy
inline %28h

  mov  rsi, r10  
  xor  rax, rax
  mov  al, byte ptr [rsi]
  mov  [rbx], rax

end

// ; wcopy
inline %29h

  mov  rsi, r10  
  xor  rax, rax
  mov  ax, word ptr [rsi]
  mov  [rbx], rax

end


// ; xpeekeq
inline %02Ah

  cmovz rbx, r10

end


// ; trylock
inline %02Bh

  xor  eax, eax

end

// ; freelock
inline %02Ch

end

// ; parent
inline %02Dh

  mov rbx, [rbx - elPackageOffset]

end

// ; xget
inline %02Eh

  mov  rbx, [rbx + rdx*8]

end

// ; xcall
inline %02Fh

  call rbx

end

// ; xfsave
inline %30h

  fstp qword ptr [rbx]

end

// ; xquit
inline %34h

  mov  rax, rdx
  ret

end

// ; dfree
inline %35h

  lea  rax, [rdx*8]
  add  eax, 7
  and  eax, 0FFFFFFF0h

  add  rsp, rax

end

// ; loadz (zero-extend 32 -> 64)
inline %33h

  movsxd rdx, dword ptr [rbx]
  and    edx, 0FFFFFFFFh

end

// ; wloadz (zero-extend 16 -> 64)
inline %36h

  movsxd rdx, dword ptr [rbx]
  and    edx, 0FFFFh

end

// ; lfsave (signed 64-bit integer -> float)
inline %37h

  push rdx
  fild qword ptr [rsp]
  fstp qword ptr [rbx]
  add  rsp, 8

end

// ; fadd
inline %070h

  mov  rax, r10
  fld   qword ptr [rbx]
  fild  [rax]
  faddp
  fstp  qword ptr [rbx]

end

// ; fsub
inline %071h

  mov  rax, r10
  fld   qword ptr [rbx]
  fild  [rax]
  fsubp
  fstp  qword ptr [rbx]

end

// ; fmul
inline %072h

  mov  rax, r10
  fld   qword ptr [rbx]
  fild  [rax]
  fmulp
  fstp  qword ptr [rbx]

end

// ; fidiv
inline %073h

  mov  rax, r10
  fld   qword ptr [rbx]
  fild  dword ptr [rax]
  fdivp
  fstp  qword ptr [rbx]

end

// ; shl
inline %075h

  mov  ecx, __n_1
  shl  edx, cl

end

// ; shl
inline %275h

  shl  edx, 1

end

// ; shl
inline %375h

  shl  edx, 2

end

// ; shl
inline %475h

  shl  edx, 3

end

// ; shr
inline %076h

  mov  ecx, __n_1
  shr  edx, cl

end

// ; shr
inline %276h

  shr  edx, 1

end

// ; shr
inline %376h

  shr  edx, 2

end

// ; shr
inline %476h

  shr  edx, 3

end

// ; xsaven
inline %077h

  mov  eax, __n_1
  mov  dword ptr [rbx], eax

end

// ; xsaven
inline %177h

  xor  eax, eax
  mov  dword ptr [rbx], eax

end

// ; fabsdp
inline %078h

  mov   rax, r10
  lea   rdi, [rbp + __arg32_1]
  fld   qword ptr [rax]
  fabs
  fstp  qword ptr [rdi]    // ; store result 

end 

// ; fsqrtdp
inline %079h

  mov   rax, r10
  lea   rdi, [rbp + __arg32_1]
  fld   qword ptr [rax]
  fsqrt
  fstp  qword ptr [rdi]    // ; store result 

end 

// ; fexpdp
inline %07Ah

  mov   rax, r10
  lea   rdi, [rbp + __arg32_1]
  fld   qword ptr [rax]
  xor   edx, edx

  fldl2e                  // ; ->log2(e)
  fmulp                   // ; ->log2(e)*Src
                                                              
  // ; the FPU can compute the antilog only with the mantissa
  // ; the characteristic of the logarithm must thus be removed
      
  fld   st(0)             // ; copy the logarithm
  frndint                 // ; keep only the characteristic
  fsub  st(1),st(0)       // ; keeps only the mantissa
  fxch                    // ; get the mantissa on top

  f2xm1                   // ; ->2^(mantissa)-1
  fld1
  faddp                   // ; add 1 back

  //; the number must now be readjusted for the characteristic of the logarithm

  fscale                  // ;, scale it with the characteristic
      
  fstsw ax                // ; retrieve exception flags from FPU
  shr   al,1              // ; test for invalid operation
  jc    short lErr        // ; clean-up and return if error
      
  // ; the characteristic is still on the FPU and must be removed
  
  fstp  st(1)             // ; get rid of the characteristic

  fstp  qword ptr [rdi]    // ; store result 
  mov   edx, 1
  jmp   short labEnd
  
lErr:
  ffree st(1)
  
labEnd:

end 

// ; flndp
inline %07Bh

  mov   rax, r10
  lea   rdi, [rbp + __arg32_1]
  fld   qword ptr [rax]

  fldln2
  fxch
  fyl2x                   // ->[log2(Src)]*ln(2) = ln(Src)

  fstsw ax                // retrieve exception flags from FPU
  shr   al,1              // test for invalid operation
  jc    short lErr        // clean-up and return error

  fstp  qword ptr [rdi]    // store result 
  mov   edx, 1
  jmp   short labEnd

lErr:
  ffree st(0)

labEnd:

end 

// ; fsindp
inline %07Ch

  mov   rax, r10
  lea   rdi, [rbp + __arg32_1]
  fld   qword ptr [rax]
  fldpi
  fadd  st(0),st(0)       // ; ->2pi
  fxch

lReduce:
  fprem                   // ; reduce the angle
  fsin
  fstsw ax                // ; retrieve exception flags from FPU
  shr   al,1              // ; test for invalid operation
  // ; jc    short lErr        // ; clean-up and return error
  sahf                    // ; transfer to the CPU flags
  jpe   short lReduce     // ; reduce angle again if necessary
  fstp  st(1)             // ; get rid of the 2pi

  fstp  qword ptr [rdi]    // ; store result 

end 

// ; fcosdp
inline %07Dh

  mov   rax, r10
  lea   rdi, [rbp + __arg32_1]
  fld   qword ptr [rax]
  fcos
  fstp  qword ptr [rdi]    // ; store result 

end 

// ; farctandp
inline %07Eh

  mov   rax, r10
  lea   rdi, [rbp + __arg32_1]
  fld   qword ptr [rax]
  fld1
  fpatan                   // i.e. arctan(Src/1)
  fstp  qword ptr [rdi]    // ; store result 

end 

// ; fpidp
inline %07Fh

  lea   rdi, [rbp + __arg32_1]
  fldpi
  fstp  qword ptr [rdi]    // ; store result 

end 

// ; setr
inline %80h

  mov  rbx, __ptr64_1

end 

// ; setr 0
inline %180h

  xor  rbx, rbx

end 

// ; setr -1
inline %980h

  mov    ebx, __arg32_1
  movsxd rbx, ebx

end 

// ; setddisp
inline %81h

  lea  rbx, [rbp + __arg32_1]

end 

// ; nlen n
inline %82h

  mov  eax, struct_mask_inv
  and  eax, dword ptr [rbx-elSizeOffset]
  mov  ecx, __n_1
  cdq
  idiv ecx
  mov  rdx, rax

end

// ; nlen 1
inline %182h

  mov  edx, struct_mask_inv
  mov  ecx, dword ptr [rbx-elSizeOffset]
  and  edx, ecx

end

// ; nlen 2
inline %282h

  mov  edx, struct_mask_inv
  mov  ecx, dword ptr [rbx-elSizeOffset]
  and  edx, ecx
  shr  edx, 1

end

// ; nlen 4
inline %382h

  mov  edx, struct_mask_inv
  mov  ecx, dword ptr [rbx-elSizeOffset]
  and  edx, ecx
  shr  edx, 2

end

// ; nlen 8
inline %482h

  mov  edx, struct_mask_inv
  mov  ecx, dword ptr [rbx-elSizeOffset]
  and  edx, ecx
  shr  edx, 3

end

// ; xassigni
inline %83h

  mov  [rbx + __arg32_1], r10

end

// ; peekr
inline %84h

  mov  rax, __ptr64_1
  mov  rbx, [rax]

end 

// ; storer
inline %85h

  mov  rax, __ptr64_1
  mov  [rax], rbx

end 

// ; xswapsi
inline %86h

  mov  rax, [rsp+__arg32_1]
  mov  [rsp+__arg32_1], r10
  mov  r10, rax

end

// ; xswapsi 0
inline %186h

end

// ; xswapsi 1
inline %286h

  mov  rax, r11
  mov  r11, r10
  mov  r10, rax

end

// ; swapsi
inline %87h

  mov  rax, [rsp+__arg32_1]
  mov  [rsp+__arg32_1], rbx
  mov  rbx, rax

end

// ; swapsi 0
inline %187h

  mov  rax, r10
  mov  r10, rbx
  mov  rbx, rax

end

// ; swapsi 1
inline %287h

  mov  rax, r11
  mov  r11, rbx
  mov  rbx, rax

end

// ; movm
inline %88h

  mov  edx, __arg32_1

end

// ; movn
inline %89h

  mov  edx, __n_1

end

// ; loaddp
inline %8Ah

  movsxd rdx, dword ptr [rbp + __arg32_1]

end 

// ; xcmpdp
inline %8Bh

  mov  ecx, dword ptr [rbp + __arg32_1]
  cmp  edx, ecx 

end 

// ; subn
inline %8Ch

  sub  rdx, __n_1

end

// ; addn
inline %8Dh

  add  rdx, __n_1

end

// ; setfp
inline %8Eh

  lea  rbx, qword ptr [rbp + __arg32_1]

end 

// ; creater r
inline %08Fh

  mov  rax, [r10]
  mov  ecx, page_ceil
  shl  eax, 3
  add  ecx, eax
  and  ecx, page_mask 
  call %GC_ALLOC

  mov  rcx, r10
  mov  rax, __ptr64_1
  mov  ecx, dword ptr [rcx]
  shl  ecx, 3

  mov  [rbx - elSizeOffset], rcx
  mov  [rbx - elVMTOffset], rax

end

// ; copy
inline %90h

  mov  rsi, r10
  mov  ecx, __n_1 
  mov  rdi, rbx
  rep  movsb

end

// ; copy 1
inline %290h

  mov  rax, [r10]
  mov  byte ptr [rbx], al

end

// ; copy 2
inline %390h

  mov  rax, [r10]
  mov  word ptr [rbx], ax

end

// ; copy 4
inline %590h

  mov  rax, [r10]
  mov  dword ptr [rbx], eax

end

// ; copy 8
inline %790h

  mov  rax, [r10]
  mov  [rbx], rax

end

// ; closen
inline %91h

  add  rbp, __n_1
  mov  rsp, rbp
  pop  rbp
  
end

// ; closen 0
inline %191h

  mov  rsp, rbp
  pop  rbp
  
end

// ; alloci
inline %92h

  sub  rsp, __arg32_1
  xor  rax, rax
  mov  ecx, __n_1
  mov  rdi, rsp
  rep  stos

end

// ; alloci 0
inline %192h

end

// ; alloci 1
inline %292h

  push 0

end

// ; alloci 2
inline %392h

  push 0
  push 0

end

// ; alloci 3
inline %492h

  push 0
  push 0
  push 0

end

// ; alloci 4
inline %592h

  push 0
  push 0
  push 0
  push 0

end

// ; freei
inline %93h

  add  rsp, __arg32_1

end

// ; andn
inline %94h

  and  edx, __n_1

end

// ; readn
inline %95h

  mov  ecx, __n_1 
  mov  eax, edx
  imul eax, ecx
  mov  rsi, r10
  add  rsi, rax
  mov  rdi, rbx
  rep  movsb

end

// ; writen
inline %96h

  mov  ecx, __n_1 
  mov  eax, edx
  imul eax, ecx
  mov  rdi, r10
  add  rdi, rax
  mov  rsi, rbx
  rep  movsb

end

// ; cmpn n
inline %097h

  cmp  edx, __n_1

end

// ; nconf dp
inline %098h

  lea   rdi, [rbp + __arg32_1]
  fld   qword ptr [rbx]
  fistp dword ptr [rdi]

end

// ; ftrunc dp
inline %099h

  mov   rsi, r10
  lea   rdi, [rbp + __arg32_1]

  mov   ecx, 0
  fld   qword ptr [rsi]

  push  rcx                // reserve space on stack
  fstcw word ptr [rsp]     // get current control word
  mov   rdx, [rsp]
  or    dx,0c00h           // code it for truncating
  push  rdx
  fldcw word ptr [rsp]    // change rounding code of FPU to truncate

  frndint                  // truncate the number
  pop   rdx                // remove modified CW from CPU stack
  fldcw word ptr [rsp]     // load back the former control word
  pop   rdx                // clean CPU stack
      
  fstsw ax                 // retrieve exception flags from FPU
  shr   al,1               // test for invalid operation
  jc    short labErr       // clean-up and return error

labSave:
  fstp  qword ptr [rdi]    // store result
  jmp   short labEnd
  
labErr:
  ffree st(1)
  
labEnd:

end

// ; dcopy
inline %9Ah

  mov  rsi, r10
  mov  ecx, __n_1 
  imul ecx, edx
  mov  rdi, rbx
  rep  movsb

end

// ; orn
inline %9Bh

  or  edx, __n_1

end

// ; muln
inline %9Ch

  mov   eax, __n_1
  imul  edx, eax

end

// ; xadddpn
inline %09Dh

  mov  eax, dword ptr [rbp+__arg32_1]
  add  edx, eax

end

// ; xsetfp
inline %09Eh

  lea  rax, [rdx*8]
  lea  rbx, [rbp + rax + __arg32_1]

end 

// ; frounddp
inline %09Fh

  lea   rdi, [rbp + __arg32_1]
  mov   rax, r10

  mov   ecx, 0
  fld   qword ptr [rax]

  push  rcx                // reserve space on stack
  fstcw word ptr [rsp]     // get current control word

  mov   rdx, [rsp]
  and   dx,0F3FFh          // code it for code it for rounding 
  push  rdx
  fldcw word ptr [rsp]     // change rounding code of FPU to truncate

  frndint                  // round the number
  pop   rdx                // remove modified CW from CPU stack
  fldcw word ptr [rsp]     // load back the former control word
  pop   rdx                // clean CPU stack
      
  fstsw ax                 // retrieve exception flags from FPU
  shr   al,1               // test for invalid operation
  jc    short labErr       // clean-up and return error

labSave:
  fstp  qword ptr [rdi]    // store result
  jmp   short labEnd
  
labErr:
  ffree st(1)
  
labEnd:

end 

// ; savedp
inline %0A0h

  mov  dword ptr[rbp + __arg32_1], edx

end

// ; storefp
inline %0A1h

  mov  qword ptr [rbp + __arg32_1], rbx

end

// ; savesi
inline %0A2h

  mov eax, edx
  mov [rsp + __arg32_1], rax

end 

// ; savesi 0
inline %1A2h

  mov r10, rdx

end 

// ; savesi 1
inline %2A2h

  mov r11, rdx

end 

// ; storesi
inline %0A3h

  mov qword ptr [rsp + __arg32_1], rbx

end 

// ; storesi 0
inline %1A3h

  mov r10, rbx

end 

// ; storesi 1
inline %2A3h

  mov r11, rbx

end 

// ; xflushsi i
inline %0A4h

end 

// ; xflushsi 0
inline %1A4h

  mov [rsp+__arg32_1], r10

end 

// ; xflushsi 1
inline %2A4h

  mov [rsp+__arg32_1], r11

end 

// ; geti
inline %0A5h

  mov  rbx, [rbx + __arg32_1]

end

// ; assigni
inline %0A6h

  mov  rax, rbx

  // calculate write-barrier address
  mov  rcx, [data : %CORE_GC_TABLE + gc_header]
  sub  rax, [data : %CORE_GC_TABLE + gc_start]
  shr  rax, page_size_order
  mov  [rbx + __arg32_1], r10
  mov  byte ptr [rax + rcx], 1  

end

// ; xrefreshsi i
inline %0A7h

end 

// ; xrefreshsi 0
inline %1A7h

  mov r10, [rsp+__arg32_1]

end 

// ; xrefreshsi 1
inline %2A7h

  mov r11, [rsp+__arg32_1]

end 

// ; peekfi
inline %0A8h

  mov  rbx, qword ptr [rbp + __arg32_1]

end 

// ; peeksi
inline %0A9h

  mov rbx, qword ptr [rsp + __arg32_1]

end 

// ; peeksi 0
inline %1A9h

  mov rbx, r10

end 

// ; peeksi 1
inline %2A9h

  mov rbx, r11

end 

// ; lsavedp
inline %0AAh

  mov  [rbp + __arg32_1], rdx

end

// ; lsavesi
inline %0ABh

  mov qword ptr [rsp + __arg32_1], rdx

end 

// ; lsavesi 0
inline %1ABh

  mov r10, rdx

end 

// ; lsavesi 1
inline %2ABh

  mov r11, rdx

end 

// ; lloaddp
inline %0ACh

  lea  rdi, [rbp + __arg32_1]
  mov  rdx, [rdi]

end

// ; xfillr
inline % 0ADh

  mov  rcx, r10
  mov  rax, __ptr64_1
  mov  ecx, dword ptr [rcx]
  mov  rdi, rbx
  rep  stos

end

// ; xfillr i,0
inline % 1ADh

  mov  rcx, r10
  xor  rax, rax
  mov  ecx, dword ptr [rcx]
  mov  rdi, rbx
  rep  stos

end

// ; xstorei
inline % 0AEh

  mov  r10, [rbx + __arg32_1]

end

// ; setsp
inline % 0AFh

  lea   rbx, [rsp + __arg32_1]

end

// ; callr
inline %0B0h

  call __relptr32_1

end

// ; callvi
inline % 0B1h

  mov  rax, [rbx - elVMTOffset]
  call [rax + __arg32_1]

end

// ; jumpvi
inline % 0B5h

  mov  rax, [rbx - elVMTOffset]
  jmp  [rax + __arg32_1]

end

// ; xredirect
inline % 0B6h // (rbx - object, rdx - message, r10 - arg0, r11 - arg1)

  mov  r15, rdx
  mov  r14, [rbx - elVMTOffset]
  xor  ecx, ecx

  and  edx, ARG_ACTION_MASK
  mov  eax, __arg32_1
  and  eax, ~ARG_MASK
  or   edx, eax
  mov  rsi, qword ptr[r14 - elVMTSizeOffset]

labSplit:
  test esi, esi
  jz   short labEnd

labStart:
  shr   esi, 1
  lea   r13, [rsi*2]
  setnc cl
  cmp   rdx, [r14+r13*8]
  je    short labFound
  lea   r8, [r14+r13*8]
  jb    short labSplit
  lea   r14, [r8+16]
  sub   esi, ecx
  jmp   labSplit
  nop
  nop
labFound:
  mov   rdx, r15
  jmp   [r14+r13*8+8]

labEnd:
  mov   rdx, r15
                               
end

// ; peektls
inline %0BBh

end

// ; storetls
inline %0BCh

end

// ; xladddpn
inline %0BDh

  mov  rax, qword ptr [rbp+__arg32_1]
  add  rdx, rax

end

// ; addm
inline %0BEh

  add  edx, __arg32_1

end

// ; cmpr r
inline %0C0h

  mov  rax, __ptr64_1
  cmp  rbx, rax

end 

// ; cmpr 0
inline %1C0h

  test rbx, rbx

end 

// ; cmpr -1
inline %9C0h

  mov    eax, __arg32_1
  movsxd rax, eax
  cmp    rbx, rax

end 

// ; fcmpn 8
inline %0C1h

  mov    rsi, r10
  xor    eax, eax
  fld    qword ptr [rbx]
  mov    ecx, 1
  fld    qword ptr [rsi]
  fcomip st, st(1)
  sete   al
  seta   ah
  fstp   st(0)
  cmp    eax, ecx

end

// ; fcmpn 4
inline %8C1h

  mov    rsi, r10
  xor    eax, eax
  fld    dword ptr [rbx]
  mov    ecx, 1
  fld    dword ptr [rsi]
  fcomip st, st(1)
  sete   al
  seta   ah
  fstp   st(0)
  cmp    eax, ecx

end

// ; icmpn 4
inline %0C2h

  mov  rax, [r10]
  cmp  eax, dword ptr[rbx]

end

// ; icmpn 1
inline %1C2h

  mov  rax, [r10]
  cmp  al, byte ptr [rbx]

end

// ; icmpn 2
inline %2C2h

  mov  rax, [r10]
  cmp  ax, word ptr [rbx]

end

// ; icmpn 8
inline %4C2h

  mov  rax, [r10]
  cmp  rax, [rbx]

end

// ; tstflg
inline %0C3h

  mov  rcx, [rbx - elVMTOffset] 
  mov  rax, [rcx - elVMTFlagOffset]
  test eax, __n_1

end

// ; tstn
inline %0C4h

  test edx, __n_1

end

// ; tstm
inline % 0C5h

  mov  eax, __arg32_1
  mov  r14, [rbx - elVMTOffset]
  xor  ecx, ecx
  mov  rsi, qword ptr[r14 - elVMTSizeOffset]

labSplit:
  test esi, esi
  jz   short labEnd

labStart:
  shr   esi, 1
  lea   r13, [rsi*2]
  setnc cl
  cmp   rax, [r14+r13*8]
  je    short labFound
  lea   r8, [r14+r13*8]
  jb    short labSplit
  lea   r14, [r8+16]
  sub   esi, ecx
  jmp   labSplit
  nop
  nop
labFound:
  mov  esi, 1

labEnd:
  cmp  esi, 1
                               
end

// ; xcmpsi
inline %0C6h

  cmp rdx, qword ptr [rsp + __arg32_1]

end 

// ; xcmpsi 0
inline %1C6h

  cmp rdx, r10

end 

// ; xcmpsi 1
inline %2C6h

  cmp rdx, r11

end 

// ; xcallext
inline %0C7h

#if _WIN

  mov  r9, [rsp+24]
  mov  r8, [rsp+16]
  mov  rdx, r11
  mov  rcx, r10

#elif (_LNX || _FREEBSD)

  mov  r9, [rsp+40]
  mov  r8,  [rsp+32]
  mov  rcx, [rsp+24]
  mov  rdx, [rsp+16]
  mov  rsi, r11
  mov  rdi, r10
  add  rsp, 32

#endif

  call rbx
  mov  rdx, rax

#if (_LNX || _FREEBSD)
  sub  rsp, 32   // ; HOTFIX : to keep compatible
#endif

end

// ; xcallext
inline %1C7h

  call rbx
  mov  rdx, rax

end

// ; xcallext
inline %2C7h

#if _WIN

  mov  rcx, r10

#elif (_LNX || _FREEBSD)

  mov  rdi, r10

#endif

  call rbx
  mov  rdx, rax

end

// ; xcallext
inline %3C7h

#if _WIN

  mov  rdx, r11
  mov  rcx, r10

#elif (_LNX || _FREEBSD)

  mov  rsi, r11
  mov  rdi, r10

#endif

  call rbx
  mov  rdx, rax

end

// ; xcallext
inline %4C7h

#if _WIN

  mov  r8, [rsp+16]
  mov  rdx, r11
  mov  rcx, r10

#elif (_LNX || _FREEBSD)

  mov  rdx, [rsp+16]
  mov  rsi, r11
  mov  rdi, r10

#endif

  call rbx
  mov  rdx, rax

end

// ; xcallext
inline %5C7h

#if _WIN

  mov  r9, [rsp+24]
  mov  r8, [rsp+16]
  mov  rdx, r11
  mov  rcx, r10

#elif (_LNX || _FREEBSD)

  mov  rcx, [rsp+24]
  mov  rdx, [rsp+16]
  mov  rsi, r11
  mov  rdi, r10

#endif

  call rbx
  mov  rdx, rax

end

// ; xcallext
inline %6C7h

#if _WIN

  mov  r9, [rsp+24]
  mov  r8, [rsp+16]
  mov  rdx, r11
  mov  rcx, r10

#elif (_LNX || _FREEBSD)

  mov  r8, [rsp+32]
  mov  rcx, [rsp+24]
  mov  rdx, [rsp+16]
  mov  rsi, r11
  mov  rdi, r10

#endif

  call rbx
  mov  rdx, rax

end

// ; xcallext
inline %7C7h

#if _WIN

  mov  r9, [rsp+24]
  mov  r8, [rsp+16]
  mov  rdx, r11
  mov  rcx, r10

#elif (_LNX || _FREEBSD)

  mov  r9, [rsp+40]
  mov  r8, [rsp+32]
  mov  rcx, [rsp+24]
  mov  rdx, [rsp+16]
  mov  rsi, r11
  mov  rdi, r10

#endif

  call rbx
  mov  rdx, rax

end

// ; cmpfi
inline %0C8h

  cmp  rbx, qword ptr [rbp + __arg32_1]

end 

// ; cmpsi
inline %0C9h

  cmp rbx, qword ptr [rsp + __arg32_1]

end 

// ; cmpsi 0
inline %1C9h

  cmp rbx, r10

end 

// ; cmpsi 1
inline %2C9h

  cmp rbx, r11

end 

// ; extclosen
inline %0CAh

  add  rbp, __n_1
  mov  rsp, rbp
  pop  rbp

  add  rsp, 16
  pop  rbx
  mov  [data : %CORE_SINGLE_CONTENT + tt_stack_frame], rbx

  pop  rbp
  pop  r15
  pop  r14
  pop  r13
  pop  r12
  pop  rbx

#if _WIN

  pop  rdi
  pop  rsi
  add  rsp, 8

#elif (_LNX || _FREEBSD)

  add  rsp, 8

#endif

end

// ; extclosen 0
inline %1CAh

  mov  rsp, rbp
  pop  rbp

  add  rsp, 16
  pop  rbx
  mov  [data : %CORE_SINGLE_CONTENT + tt_stack_frame], rbx

  pop  rbp
  pop  r15
  pop  r14
  pop  r13
  pop  r12
  pop  rbx

#if _WIN

  pop  rdi
  pop  rsi
  add  rsp, 8


#elif (_LNX || _FREEBSD)

  add  rsp, 8

#endif
  
end

// ; lloadsi
inline %0CBh

  mov rdx, [rsp + __arg32_1]

end 

// ; lloadsi 0
inline %1CBh

  mov rdx, r10

end 

// ; lloadsi 1
inline %2CBh

  mov rdx, r11

end 

// ; loadsi
inline %0CCh

  movsxd rdx, dword ptr [rsp + __arg32_1]

end 

// ; loadsi 0
inline %1CCh

  mov rdx, r10

end 

// ; loadsi 1
inline %2CCh

  mov rdx, r11

end 

// ; xloadarg fi
inline %0CDh

#if _WIN

  mov  rdx, qword ptr [rbp + __arg32_1]

#elif (_LNX || _FREEBSD)

  lea  rcx, [__arg32_1 - 48] 
  mov  rdx, qword ptr [rcx]

#endif

end 

// ; xloadarg -1
inline %1CDh

#if _WIN

  mov  rdx, qword ptr [rbp + __arg32_1]

#elif (_LNX || _FREEBSD)

  mov  rdx, r12

#endif

end 

// ; xloadarg -2
inline %2CDh

#if _WIN

  mov  rdx, qword ptr [rbp + __arg32_1]

#elif (_LNX || _FREEBSD)

  mov  rdx, r13

#endif

end 

// ; xloadarg -3
inline %3CDh

#if _WIN

  mov  rdx, qword ptr [rbp + __arg32_1]

#elif (_LNX || _FREEBSD)

  mov  rdx, r14

#endif

end 

// ; xloadarg -4
inline %4CDh

#if _WIN

  mov  rdx, qword ptr [rbp + __arg32_1]

#elif (_LNX || _FREEBSD)

  mov  rdx, r15

#endif

end 

// ; xloadarg -5
inline %5CDh

#if _WIN

  mov  rdx, qword ptr [rbp + __arg32_1]

#elif (_LNX || _FREEBSD)

  mov  rdx, r8

#endif

end 

// ; xloadarg -6
inline %6CDh

#if _WIN

  mov  rdx, qword ptr [rbp + __arg32_1]

#elif (_LNX || _FREEBSD)

  mov  rdx, r9

#endif

end 

// ; xcreater r
inline %0CEh

  mov  rax, [r10]
  mov  ecx, page_ceil
  shl  eax, 3
  add  ecx, eax
  and  ecx, page_mask 
  call %GC_ALLOCPERM

  mov  rcx, r10
  mov  rax, __ptr64_1
  mov  ecx, dword ptr [rcx]
  shl  ecx, 3

  mov  [rbx - elSizeOffset], rcx
  mov  [rbx - elVMTOffset], rax

end

// ; system
inline %0CFh

end

// ; system minor collect
inline %1CFh

  xor  ecx, ecx                 // ; size = 0
  xor  edx, edx                 // ; fullMode = 0
  push rbx 
  push rcx 
  call %GC_COLLECT
  add  rsp, 8
  pop  rbx


end

// ; system full collect
inline %2CFh

  xor  ecx, ecx                 // ; size = 0
  mov  edx, 1                   // ; fullMode = 1 (edx, not ecx - ecx is the size)
  push rbx 
  push rcx 
  call %GC_COLLECT
  add  rsp, 8
  pop  rbx

end

// ; system startup
inline %4CFh

  finit

#if _FREEBSD

  push 0 
  mov  rax, rdi

#elif _LNX

  mov  rax, rsp

#endif

  mov  [data : %CORE_SINGLE_CONTENT + tt_stack_root], rsp

#if _WIN

  mov  rax, rsp
  call %PREPARE

#elif (_LNX || _FREEBSD)

  call %PREPARE

  xor  rbp, rbp
  push rbp                 // ; note an extra push to simulate the function entry

#endif

end

// ; system stack allocation
inline %5CFh

  pop  rsi

  // ; align to make it 10h alignment
  add  rdx, 1
  and  rdx, 0FFFFFFFEh

  lea  rax, [rdx*8]
  sub  rsp, rax
  mov  rcx, rdx
  xor  rax, rax
  mov  rdi, rsp
  rep  stos

  push rsi

end

// ; faddndp
inline %0D0h

  mov  rsi, r10
  lea  rdi, [rbp + __arg32_1]

  fld   qword ptr [rdi]
  fadd  qword ptr [rsi] 
  fstp  qword ptr [rdi]

end

// ; faddndp 4, dp
inline %8D0h

  mov  rsi, r10
  lea  rdi, [rbp + __arg32_1]

  fld   dword ptr [rdi]
  fadd  dword ptr [rsi] 
  fstp  dword ptr [rdi]

end

// ; fsubndp
inline %0D1h

  mov  rsi, r10
  lea  rdi, [rbp + __arg32_1]

  fld   qword ptr [rdi]
  fsub  qword ptr [rsi] 
  fstp  qword ptr [rdi]

end

// ; fsubndp 4, dp
inline %8D1h

  mov  rsi, r10
  lea  rdi, [rbp + __arg32_1]

  fld   dword ptr [rdi]
  fsub  dword ptr [rsi] 
  fstp  dword ptr [rdi]

end

// ; fmulndp
inline %0D2h

  mov  rsi, r10
  lea  rdi, [rbp + __arg32_1]

  fld   qword ptr [rdi]
  fmul  qword ptr [rsi] 
  fstp  qword ptr [rdi]

end

// ; fmulndp 4, dp
inline %8D2h

  mov  rsi, r10
  lea  rdi, [rbp + __arg32_1]

  fld   dword ptr [rdi]
  fmul  dword ptr [rsi] 
  fstp  dword ptr [rdi]

end

// ; fdivndp
inline %0D3h

  mov  rsi, r10
  lea  rdi, [rbp + __arg32_1]

  fld   qword ptr [rdi]
  fdiv  qword ptr [rsi] 
  fstp  qword ptr [rdi]

end

// ; fdivndp 4, dp
inline %8D3h

  mov  rsi, r10
  lea  rdi, [rbp + __arg32_1]

  fld   dword ptr [rdi]
  fdiv  dword ptr [rsi] 
  fstp  dword ptr [rdi]

end

// ; udivndp
inline %0D4h

  mov  rcx, [r10]
  xor  edx, edx 
  mov  rax, [rbp+__arg32_1]
  div  ecx
  mov  dword ptr [rbp+__arg32_1], eax

end

// ; xsavedispn
inline %0D5h

  mov  eax, __n_2
  mov  dword ptr [rbx+__arg32_1], eax

end

// ; xlabeldpr
inline %0D6h

  lea  rdi, [rbp + __arg32_1]
  mov  rcx, __ptr64_2
  mov  [rdi], rcx

end

// ; selgrrr
inline %0D7h

  mov   rax, __ptr64_1
  mov   rbx, __ptr64_2
  cmovg rbx, rax

end

// ; ianddpn
inline %0D8h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  and  dword ptr [rdi], eax

end

// ; ianddpn
inline %1D8h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  and  byte ptr [rdi], al

end

// ; ianddpn
inline %2D8h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  and  word ptr [rdi], ax

end

// ; ianddpn
inline %4D8h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  and  [rdi], rax

end

// ; iordpn
inline %0D9h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  or   dword ptr [rdi], eax

end

// ; iordpn
inline %1D9h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  or   byte ptr [rdi], al

end

// ; iordpn
inline %2D9h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  or   word ptr [rdi], ax

end

// ; iordpn
inline %4D9h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  or   [rdi], rax

end

// ; ixordpn
inline %0DAh

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  xor  dword ptr [rdi], eax

end

// ; ixordpn
inline %1DAh

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  xor  byte ptr [rdi], al

end

// ; ixordpn
inline %2DAh

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  xor  word ptr [rdi], ax

end

// ; ixordpn
inline %4DAh

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  xor  [rdi], rax

end

// ; inotdpn
inline %0DBh

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  not  rax
  mov  dword ptr [rdi], eax

end

// ; inotdpn 1
inline %1DBh

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  not  rax
  mov  byte ptr [rdi], al

end

// ; inotdpn 2
inline %2DBh

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  not  rax
  mov  word ptr [rdi], ax

end

// ; inotdpn 8
inline %4DBh

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  not  rax
  mov  [rdi], rax

end

// ; ishldpn
inline %0DCh

  lea  rdi, [rbp + __arg32_1]
  mov  rcx, [r10]
  mov  eax, dword ptr [rdi]
  shl  eax, cl
  mov  dword ptr [rdi], eax

end

// ; ishldpn 1
inline %1DCh

  lea  rdi, [rbp + __arg32_1]
  mov  rcx, [r10]
  mov  eax, dword ptr [rdi]
  and  eax, 0FFh
  shl  eax, cl
  mov  byte ptr [rdi], al

end

// ; ishldpn 2
inline %2DCh

  lea  rdi, [rbp + __arg32_1]
  mov  rcx, [r10]
  mov  eax, dword ptr [rdi]
  and  eax, 0FFFFh
  shl  eax, cl
  mov  word ptr [rdi], ax

end

// ; ishldpn 8
inline %4DCh

  lea  rdi, [rbp + __arg32_1]
  mov  rcx, [r10]
  mov  rax, [rdi]
  shl  rax, cl
  mov  [rdi], rax

end

// ; ishrdpn
inline %0DDh

  lea  rdi, [rbp + __arg32_1]
  mov  rcx, [r10]
  mov  eax, dword ptr [rdi]
  shr  eax, cl
  mov  dword ptr [rdi], eax

end

// ; ishrdpn 1
inline %1DDh

  lea  rdi, [rbp + __arg32_1]
  mov  rcx, [r10]
  mov  eax, dword ptr [rdi]
  and  eax, 0FFh
  shr  eax, cl
  mov  byte ptr [rdi], al

end

// ; ishrdpn 2
inline %2DDh

  lea  rdi, [rbp + __arg32_1]
  mov  rcx, [r10]
  mov  eax, dword ptr [rdi]
  and  eax, 0FFFFh
  shr  eax, cl
  mov  word ptr [rdi], ax

end

// ; ishrdpn 8
inline %4DDh

  lea  rdi, [rbp + __arg32_1]
  mov  rcx, [r10]
  mov  rax, [rdi]
  shr  rax, cl
  mov  [rdi], rax

end

// ; selultrr
inline %0DFh

  mov   rax, [r10]
  cmp   eax, dword ptr[rbx]
  mov   rcx, __ptr64_1
  mov   rbx, __ptr64_2
  cmovb rbx, rcx

end

// ; copydpn
inline %0E0h

  mov  rsi, r10
  lea  rdi, [rbp + __arg32_1]
  mov  ecx, __n_2
  rep  movsb

end

// ; copydpn dpn, 1
inline %1E0h

  mov  rax, [r10]
  mov  byte ptr [rbp + __arg32_1], al

end

// ; copydpn dpn, 2
inline %2E0h

  mov  rax, [r10]
  mov  word ptr [rbp + __arg32_1], ax

end

// ; copydpn dpn, 4
inline %3E0h

  mov  rax, [r10]
  mov  dword ptr [rbp + __arg32_1], eax

end

// ; copydpn dpn, 8
inline %4E0h

  mov  rax, [r10]
  mov  [rbp + __arg32_1], rax

end

// ; iaddndp
inline %0E1h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  add  dword ptr [rdi], eax

end

// ; iaddndp
inline %1E1h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  add  byte ptr [rdi], al

end

// ; iaddndp
inline %2E1h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  add  word ptr [rdi], ax

end

// ; iaddndp
inline %4E1h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  add  [rdi], rax

end

// ; isubndp
inline %0E2h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  sub  dword ptr[rdi], eax

end

// ; isubndp
inline %1E2h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  sub  byte ptr [rdi], al

end

// ; isubndp
inline %2E2h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  sub  word ptr [rdi], ax

end

// ; isubndp
inline %4E2h

  lea  rdi, [rbp + __arg32_1]
  mov  rax, [r10]
  sub  [rdi], rax

end

// ; imulndp
inline %0E3h

  mov  rcx, [r10]
  mov  rax, [rbp+__arg32_1]
  imul ecx
  mov  dword ptr [rbp+__arg32_1], eax

end

// ; imulndp
inline %1E3h

  mov  rcx, [r10]
  mov  rax, [rbp+__arg32_1]
  imul cl
  mov  byte ptr [rbp+__arg32_1], al

end

// ; imulndp
inline %2E3h

  mov  rcx, [r10]
  mov  rax, [rbp+__arg32_1]
  imul cx
  mov  word ptr [rbp+__arg32_1], ax

end

// ; imulndp
inline %4E3h

  mov  rcx, [r10]
  mov  rax, [rbp+__arg32_1]
  imul rcx
  mov  [rbp+__arg32_1], rax

end

// ; idivndp
inline %0E4h

  mov  rcx, [r10]
  mov  rax, [rbp+__arg32_1]
  cdq
  idiv ecx
  mov  dword ptr [rbp+__arg32_1], eax

end

// ; idivndp
inline %1E4h

  mov  rcx, [r10]
  mov  rax, [rbp+__arg32_1]
  and  eax, 0FFh
  cdq
  idiv cl
  mov  byte ptr [rbp+__arg32_1], al

end

// ; idivndp
inline %2E4h

  mov  rcx, [r10]
  mov  rax, [rbp+__arg32_1]
  and  eax, 0FFFFh
  cdq
  idiv cx
  mov  word ptr [rbp+__arg32_1], ax

end

// ; idivndp
inline %4E4h

  mov  rcx, [r10]
  xor  rdx, rdx
  mov  rax, [rbp+__arg32_1]
  idiv rcx
  mov  [rbp+__arg32_1], rax

end

// ; nsavedpn
inline %0E5h

  mov  eax, __n_2
  mov  dword ptr [rbp+__arg32_1], eax

end

// ; xhookdpr
inline %0E6h

  lea  rdi, [rbp + __arg32_1]
  mov  rcx, __ptr64_2
  mov  rax, [data : %CORE_SINGLE_CONTENT + et_current]

  mov  [rdi + es_prev_struct], rax
  mov  [rdi + es_catch_frame], rbp
  mov  [rdi + es_catch_level], rsp
  mov  [rdi + es_catch_addr], rcx

  mov  [data : %CORE_SINGLE_CONTENT + et_current], rdi

end

// ; xnewnr n, r
inline %0E7h

  lea  rbx, [rbx + elObjectOffset]

  mov  ecx, __n_1
  mov  rax, __ptr64_2
  mov  [rbx - elVMTOffset], rax
  mov  dword ptr [rbx - elSizeOffset], ecx

end

// ; nadddpn
inline %0E8h

  mov  eax, __n_2
  add  dword ptr [rbp+__arg32_1], eax

end

// ; dcopydpn
inline %0E9h

  mov  rsi, r10
  lea  rdi, [rbp + __arg32_1]
  mov  ecx, __n_2
  imul ecx, edx
  rep  movsb

end


// ; xwriteon
inline %0EAh

  mov  rdi, r10
  mov  ecx, __n_2
  lea  rsi, [rbx + __arg32_1]
  rep  movsb

end

// ; xcopyon
inline %0EBh

  mov  rsi, r10
  mov  ecx, __n_2
  lea  rdi, [rbx + __arg32_1]
  rep  movsb

end

// ; vjumpmr
inline % 0ECh

  mov  rax, [rbx - elVMTOffset]
  jmp  [rax + __arg32_1]

end

// ; vjumpmr
inline % 06ECh

  mov  rax, [rbx - elVMTOffset]
  mov  rdi, [rax - elVMTSizeOffset]
  shl  rdi, 4
  lea  rax, [rax + rdi]
  jmp  [rax + __arg32_1]

end

// ; jumpmr
inline %0EDh

  jmp __relptr32_2

end

// ; seleqrr
inline %0EEh

  mov   rax, __ptr64_1
  mov   rbx, __ptr64_2
  cmovz rbx, rax

end

// ; selltrr
inline %0EFh

  mov   rax, __ptr64_1
  mov   rbx, __ptr64_2
  cmovl rbx, rax

end

// ; openin
inline %0F0h

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  sub  rsp, __n_2
  push rbp
  push rax
  mov  rbp, rsp
  mov  rcx, __n_1
  sub  rsp, __arg32_1
  mov  rdi, rsp
  rep  stos

end 

// ; openin 0, n
inline %1F0h

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  sub  rsp, __n_2
  push rbp
  push rax
  mov  rbp, rsp

end 

// ; openin 1, n
inline %2F0h

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  sub  rsp, __n_2
  push rbp
  push rax
  mov  rbp, rsp
  push rax
  push rax

end 

// ; openin 2, n
inline %3F0h

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  sub  rsp, __n_2
  push rbp
  push rax
  mov  rbp, rsp
  push rax
  push rax

end 

// ; openin 3, n
inline %4F0h

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  sub  rsp, __n_2
  push rbp
  push rax
  mov  rbp, rsp
  push rax
  push rax
  push rax
  push rax

end 

// ; openin 4, n
inline %5F0h

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  sub  rsp, __n_2
  push rbp
  push rax
  mov  rbp, rsp
  push rax
  push rax
  push rax
  push rax

end 

// ; openin i, 0
inline %6F0h

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  mov  rcx, __n_1
  sub  rsp, __arg32_1
  mov  rdi, rsp
  rep  stos

end 

// ; openin 0, 0
inline %7F0h

  push rbp
  mov  rbp, rsp

end 

// ; openin 1, 0
inline %8F0h

  push rbp
  mov  rbp, rsp
  push 0
  push 0

end 

// ; openin 2, 0
inline %9F0h

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  push rax
  push rax

end 

// ; openin 3, 0
inline %0AF0h

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  push rax
  push rax
  push rax
  push rax

end 

// ; openin 4, 0
inline %0BF0h

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  push rax
  push rax
  push rax
  push rax

end 

// ; xstoresir
inline %0F1h

  mov  rax, __ptr64_2
  mov  qword ptr [rsp+__arg32_1], rax

end

// ; xstoresir :0, ...
inline %1F1h

  mov  r10, __ptr64_2

end

// ; xstoresir :1, ...
inline %2F1h

  mov  r11, __ptr64_2

end

// ; xstoresir :0, 0
inline %6F1h

  mov  r10, 0

end

// ; xstoresir :1, 0
inline %7F1h

  mov  r11, 0

end

// ; xstoresir :0, -1
inline %9F1h

  mov  r10, -1

end

// ; xstoresir :1, -1
inline %0AF1h

  mov  r11, -1

end

// ; extopenin
inline %0F2h

#if _WIN

  mov  [rsp+8], rcx
  mov  [rsp+16], rdx
  mov  [rsp+24], r8
  mov  [rsp+32], r9

  push 0 
  push rsi
  push rdi
  push rbx

#elif (_LNX || _FREEBSD)

  push 0 
  push rbx

#endif

  push r12
  push r13
  push r14
  push r15

#if (_LNX || _FREEBSD)
  mov  r12, rdi
  mov  r13, rsi
  mov  r14, rdx
  mov  r15, rcx
#endif

  push rbp     
  mov  rax, [data : %CORE_SINGLE_CONTENT + tt_stack_frame]
  push rax 

  mov  rbp, rax
  xor  eax, eax
  push rbp
  push rax
  mov  rbp, rsp

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  sub  rsp, __n_2
  push rbp
  push rax
  mov  rbp, rsp
  mov  rcx, __n_1
  sub  rsp, __arg32_1
  mov  rdi, rsp
  rep  stos
  mov  r10, rax
  mov  r11, rax

end 

// ; extopenin 0, n
inline %1F2h

#if _WIN

  mov  [rsp+8], rcx
  mov  [rsp+16], rdx
  mov  [rsp+24], r8
  mov  [rsp+32], r9

  push 0 
  push rsi
  push rdi
  push rbx

#elif (_LNX || _FREEBSD)

  push 0 
  push rbx

#endif

  push r12
  push r13
  push r14
  push r15

#if (_LNX || _FREEBSD)
  mov  r12, rdi
  mov  r13, rsi
  mov  r14, rdx
  mov  r15, rcx
#endif

  push rbp     
  mov  rax, [data : %CORE_SINGLE_CONTENT + tt_stack_frame]
  push rax 

  mov  rbp, rax
  xor  eax, eax
  push rbp
  push rax
  mov  rbp, rsp

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  sub  rsp, __n_2
  push rbp
  push rax
  mov  rbp, rsp
  mov  r10, rax
  mov  r11, rax

end 

// ; extopenin 1, n
inline %2F2h

#if _WIN

  mov  [rsp+8], rcx
  mov  [rsp+16], rdx
  mov  [rsp+24], r8
  mov  [rsp+32], r9

  push 0 
  push rsi
  push rdi
  push rbx

#elif (_LNX || _FREEBSD)

  push 0 
  push rbx

#endif

  push r12
  push r13
  push r14
  push r15

#if (_LNX || _FREEBSD)
  mov  r12, rdi
  mov  r13, rsi
  mov  r14, rdx
  mov  r15, rcx
#endif

  push rbp     
  mov  rax, [data : %CORE_SINGLE_CONTENT + tt_stack_frame]
  push rax 

  mov  rbp, rax
  xor  eax, eax
  push rbp
  push rax
  mov  rbp, rsp

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  sub  rsp, __n_2
  push rbp
  push rax
  mov  rbp, rsp
  push rax
  push rax
  mov  r10, rax
  mov  r11, rax

end 

// ; extopenin 2, n
inline %3F2h

#if _WIN

  mov  [rsp+8], rcx
  mov  [rsp+16], rdx
  mov  [rsp+24], r8
  mov  [rsp+32], r9

  push 0 
  push rsi
  push rdi
  push rbx

#elif (_LNX || _FREEBSD)

  push 0 
  push rbx

#endif

  push r12
  push r13
  push r14
  push r15

#if (_LNX || _FREEBSD)
  mov  r12, rdi
  mov  r13, rsi
  mov  r14, rdx
  mov  r15, rcx
#endif

  push rbp     
  mov  rax, [data : %CORE_SINGLE_CONTENT + tt_stack_frame]
  push rax 

  mov  rbp, rax
  xor  eax, eax
  push rbp
  push rax
  mov  rbp, rsp

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  sub  rsp, __n_2
  push rbp
  push rax
  mov  rbp, rsp
  push rax
  push rax
  mov  r10, rax
  mov  r11, rax

end 

// ; extopenin 3, n
inline %4F2h

#if _WIN

  mov  [rsp+8], rcx
  mov  [rsp+16], rdx
  mov  [rsp+24], r8
  mov  [rsp+32], r9

  push 0 
  push rsi
  push rdi
  push rbx

#elif (_LNX || _FREEBSD)

  push 0 
  push rbx

#endif

  push r12
  push r13
  push r14
  push r15

#if (_LNX || _FREEBSD)
  mov  r12, rdi
  mov  r13, rsi
  mov  r14, rdx
  mov  r15, rcx
#endif

  push rbp     
  mov  rax, [data : %CORE_SINGLE_CONTENT + tt_stack_frame]
  push rax 

  mov  rbp, rax
  xor  eax, eax
  push rbp
  push rax
  mov  rbp, rsp

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  sub  rsp, __n_2
  push rbp
  push rax
  mov  rbp, rsp
  push rax
  push rax
  push rax
  push rax
  mov  r10, rax
  mov  r11, rax

end 

// ; extopenin 4, n
inline %5F2h

#if _WIN

  mov  [rsp+8], rcx
  mov  [rsp+16], rdx
  mov  [rsp+24], r8
  mov  [rsp+32], r9

  push 0 
  push rsi
  push rdi
  push rbx

#elif (_LNX || _FREEBSD)

  push 0 
  push rbx

#endif

  push r12
  push r13
  push r14
  push r15

#if (_LNX || _FREEBSD)
  mov  r12, rdi
  mov  r13, rsi
  mov  r14, rdx
  mov  r15, rcx
#endif

  push rbp     
  mov  rax, [data : %CORE_SINGLE_CONTENT + tt_stack_frame]
  push rax 

  mov  rbp, rax
  xor  eax, eax
  push rbp
  push rax
  mov  rbp, rsp

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  sub  rsp, __n_2
  push rbp
  push rax
  mov  rbp, rsp
  push rax
  push rax
  push rax
  push rax
  mov  r10, rax
  mov  r11, rax

end 

// ; extopenin i, 0
inline %6F2h

#if _WIN

  mov  [rsp+8], rcx
  mov  [rsp+16], rdx
  mov  [rsp+24], r8
  mov  [rsp+32], r9

  push 0 
  push rsi
  push rdi
  push rbx

#elif (_LNX || _FREEBSD)

  push 0 
  push rbx

#endif

  push r12
  push r13
  push r14
  push r15

#if (_LNX || _FREEBSD)
  mov  r12, rdi
  mov  r13, rsi
  mov  r14, rdx
  mov  r15, rcx
#endif

  push rbp     
  mov  rax, [data : %CORE_SINGLE_CONTENT + tt_stack_frame]
  push rax 

  mov  rbp, rax
  xor  eax, eax
  push rbp
  push rax
  mov  rbp, rsp

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  mov  rcx, __n_1
  sub  rsp, __arg32_1
  mov  rdi, rsp
  rep  stos
  mov  r10, rax
  mov  r11, rax

end 

// ; extopenin 0, 0
inline %7F2h

#if _WIN

  mov  [rsp+8], rcx
  mov  [rsp+16], rdx
  mov  [rsp+24], r8
  mov  [rsp+32], r9

  push 0 
  push rsi
  push rdi
  push rbx

#elif (_LNX || _FREEBSD)

  push 0 
  push rbx

#endif

  push r12
  push r13
  push r14
  push r15

#if (_LNX || _FREEBSD)
  mov  r12, rdi
  mov  r13, rsi
  mov  r14, rdx
  mov  r15, rcx
#endif

  push rbp     
  mov  rax, [data : %CORE_SINGLE_CONTENT + tt_stack_frame]
  push rax 

  mov  rbp, rax
  xor  eax, eax
  push rbp
  push rax
  mov  rbp, rsp

  push rbp
  mov  rbp, rsp
  mov  r10, rax
  mov  r11, rax

end 

// ; extopenin 1, 0
inline %8F2h

#if _WIN

  mov  [rsp+8], rcx
  mov  [rsp+16], rdx
  mov  [rsp+24], r8
  mov  [rsp+32], r9

  push 0 
  push rsi
  push rdi
  push rbx

#elif (_LNX || _FREEBSD)

  push 0 
  push rbx

#endif

  push r12
  push r13
  push r14
  push r15

#if (_LNX || _FREEBSD)
  mov  r12, rdi
  mov  r13, rsi
  mov  r14, rdx
  mov  r15, rcx
#endif

  push rbp     
  mov  rax, [data : %CORE_SINGLE_CONTENT + tt_stack_frame]
  push rax 

  mov  rbp, rax
  xor  eax, eax
  push rbp
  push rax
  mov  rbp, rsp

  push rbp
  mov  rbp, rsp
  push 0
  push 0
  mov  r10, rax
  mov  r11, rax

end 

// ; extopenin 2, 0
inline %9F2h

#if _WIN

  mov  [rsp+8], rcx
  mov  [rsp+16], rdx
  mov  [rsp+24], r8
  mov  [rsp+32], r9

  push 0 
  push rsi
  push rdi
  push rbx

#elif (_LNX || _FREEBSD)

  push 0 
  push rbx

#endif

  push r12
  push r13
  push r14
  push r15

#if (_LNX || _FREEBSD)
  mov  r12, rdi
  mov  r13, rsi
  mov  r14, rdx
  mov  r15, rcx
#endif

  push rbp     
  mov  rax, [data : %CORE_SINGLE_CONTENT + tt_stack_frame]
  push rax 

  mov  rbp, rax
  xor  eax, eax
  push rbp
  push rax
  mov  rbp, rsp

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  push rax
  push rax
  mov  r10, rax
  mov  r11, rax

end 

// ; extopenin 3, 0
inline %0AF2h

#if _WIN

  mov  [rsp+8], rcx
  mov  [rsp+16], rdx
  mov  [rsp+24], r8
  mov  [rsp+32], r9

  push 0 
  push rsi
  push rdi
  push rbx

#elif (_LNX || _FREEBSD)

  push 0 
  push rbx

#endif

  push r12
  push r13
  push r14
  push r15

#if (_LNX || _FREEBSD)
  mov  r12, rdi
  mov  r13, rsi
  mov  r14, rdx
  mov  r15, rcx
#endif

  push rbp     
  mov  rax, [data : %CORE_SINGLE_CONTENT + tt_stack_frame]
  push rax 

  mov  rbp, rax
  xor  eax, eax
  push rbp
  push rax
  mov  rbp, rsp

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  push rax
  push rax
  push rax
  push rax
  mov  r10, rax
  mov  r11, rax

end 

// ; extopenin 4, 0
inline %0BF2h

#if _WIN

  mov  [rsp+8], rcx
  mov  [rsp+16], rdx
  mov  [rsp+24], r8
  mov  [rsp+32], r9

  push 0 
  push rsi
  push rdi
  push rbx

#elif (_LNX || _FREEBSD)

  push 0 
  push rbx

#endif

  push r12
  push r13
  push r14
  push r15

#if (_LNX || _FREEBSD)
  mov  r12, rdi
  mov  r13, rsi
  mov  r14, rdx
  mov  r15, rcx
#endif

  push rbp     
  mov  rax, [data : %CORE_SINGLE_CONTENT + tt_stack_frame]
  push rax 

  mov  rbp, rax
  xor  eax, eax
  push rbp
  push rax
  mov  rbp, rsp

  push rbp
  xor  rax, rax
  mov  rbp, rsp
  push rax
  push rax
  push rax
  push rax
  mov  r10, rax
  mov  r11, rax

end 

// ; movsifi
inline %0F3h

  mov  rax, qword ptr [rbp+__arg32_2]
  mov  qword ptr [rsp+__arg32_1], rax

end

// ; movsifi sp:0, fp:i2
inline %1F3h

  mov  r10, qword ptr [rbp+__arg32_2]

end

// ; movsifi sp:1, fp:i2
inline %2F3h

  mov  r11, qword ptr [rbp+__arg32_2]

end

// ; newir i, r
inline %0F4h

  mov  ecx, __arg32_1
  call %GC_ALLOC

  mov  ecx, __n_1
  mov  rax, __ptr64_2
  mov  dword ptr [rbx - elSizeOffset], ecx
  mov  [rbx - elVMTOffset], rax

end

// ; newnr n, r
inline %0F5h

  mov  ecx, __arg32_1
  call %GC_ALLOC

  mov  ecx, __n_1
  mov  rax, __ptr64_2
  mov  [rbx - elVMTOffset], rax
  mov  dword ptr [rbx - elSizeOffset], ecx

end

// ; xmovsisi
inline %0F6h

  mov  rax, [rsp+__arg32_2]
  mov  [rsp+__arg32_1], rax

end

// ; xmovsisi 0, n
inline %1F6h

  mov  r10, [rsp+__arg32_2]

end

// ; xmovsisi n, 0
inline %2F6h

  mov  [rsp+__arg32_1], r10

end

// ; xmovsisi 1, n
inline %3F6h

  mov  r11, [rsp+__arg32_2]

end

// ; xmovsisi n, 1
inline %4F6h

  mov  [rsp+__arg32_1], r11

end

// ; xmovsisi 0, 1
inline %5F6h

  mov  r10, r11

end

// ; xmovsisi 1, 0
inline %6F6h

  mov  r11, r10

end

// ; createnr n,r
inline %0F7h

  mov  rax, [r10]
  mov  ecx, page_ceil
  imul eax, __n_1
  add  ecx, eax
  and  ecx, page_mask 
  call %GC_ALLOC

  mov  rcx, r10
  mov  eax, __n_1
  mov  ecx, dword ptr [rcx]
  imul ecx, eax
  or   ecx, struct_mask

  mov  rax, __ptr64_2
  mov  [rbx - elSizeOffset], rcx
  mov  [rbx - elVMTOffset], rax

end

// ; fillir
inline % 0F8h

  mov  rax, __ptr64_2
  mov  rdi, rbx
  mov  ecx, __arg32_1
  rep  stos

end

// ; fill i,0
inline % 1F8h

  xor  rax, rax
  mov  rdi, rbx
  mov  ecx, __arg32_1
  rep  stos

end

// ; fill 1, r
inline % 2F8h

  mov  rax, __ptr64_2
  mov  [rbx], rax

end

// ; fill 1, 0
inline % 3F8h

  xor  rax, rax
  mov  [rbx], rax

end

// ; fill 2, r
inline % 4F8h

  mov  rax, __ptr64_2
  mov  [rbx], rax
  mov  [rbx+8], rax

end

// ; fill 2, 0
inline % 5F8h

  xor  eax, eax
  mov  [rbx], rax
  mov  [rbx+8], rax

end

// ; fill 3, r
inline % 6F8h

  mov  rax, __ptr64_2
  mov  [rbx], rax
  mov  [rbx+8], rax
  mov  [rbx+16], rax

end

// ; fill 3, 0
inline % 7F8h

  xor  eax, eax
  mov  [rbx], rax
  mov  [rbx+8], rax
  mov  [rbx+16], rax

end

// ; fill 4, r
inline % 8F8h

  mov  rax, __ptr64_2
  mov  [rbx], rax
  mov  [rbx+8], rax
  mov  [rbx+16], rax
  mov  [rbx+24], rax

end

// ; fill 4, 0
inline % 9F8h

  xor  eax, eax
  mov  [rbx], rax
  mov  [rbx+8], rax
  mov  [rbx+16], rax
  mov  [rbx+24], rax

end

// ; xstorefir
inline %0F9h

  mov  rax, __ptr64_2
  mov  [rbp+__arg32_1], rax

end

// ; xdispatchmr
// ; NOTE : __arg32_1 - message; __n_1 - arg count; __ptr32_2 - list, __n_2 - argument list offset
inline % 0FAh

  mov  r8,  rbx
  mov  [rsp+8], r10                      // ; saving arg0
  lea  rax, [rsp + __n_2]
  mov  [rsp+16], r11                     // ; saving arg0

  mov  rsi, __ptr64_2
  xor  edx, edx
  mov  rbx, [rsi] // ; message from overload list

labNextOverloadlist:
  mov  r9, mdata : %0
  shr  ebx, ACTION_ORDER
  lea  r13, [rbx*8]
  mov  r13, [r9 + r13 * 2 + 8]
  mov  ecx, __n_1
  lea  rbx, [r13 - 8]

labNextParam:
  sub  ecx, 1
  jnz  short labMatching

  mov  r9, __ptr64_2
  lea  r13, [rdx * 8]
  mov  rbx, r8
  mov  rax, [r9 + r13 * 2 + 8]
  mov  rdx, [r9 + r13 * 2]
  jmp  rax

labMatching:
  mov  rdi, [rax + rcx * 8]

  //; check nil
  mov   rsi, rdata : %VOIDPTR + elObjectOffset
  test  rdi, rdi                                              
  cmovz rdi, rsi

  mov  rdi, [rdi - elVMTOffset]
  mov  rsi, [rbx + rcx * 8]

labNextBaseClass:
  cmp  rsi, rdi
  jz   labNextParam
  mov  rdi, [rdi - elPackageOffset]
  and  rdi, rdi
  jnz  short labNextBaseClass

  add  edx, 1
  mov  r13, __ptr64_2
  lea  r9, [rdx * 8]
  mov  rbx, [r13 + r9 * 2] // ; message from overload list
  and  rbx, rbx
  jnz  labNextOverloadlist

  mov  rbx, r8
  mov  edx, __arg32_1

end

// ; xdispatchmr
// ; NOTE : __arg32_1 - message; __n_1 - arg count; __ptr32_2 - list, __n_2 - argument list offset
inline % 5FAh

  mov  r8,  rbx
  mov  [rsp+8], r10                      // ; saving arg0
  lea  rax, [rsp + __n_2]
  mov  [rsp+16], r11                     // ; saving arg1

  mov  rsi, __ptr64_2
  xor  edx, edx
  xor  ecx, ecx

  // ; count the number of args
  mov  rbx, rax
  mov  r9, -1
labCountParam:
  lea  rbx, [rbx+8]
  cmp  r9, [rbx]
  lea  rcx, [rcx+1]
  jnz  short labCountParam
  mov  r15, rcx

  mov  rbx, [rsi] // ; message from overload list

labNextOverloadlist:
  mov  r9, mdata : %0
  shr  ebx, ACTION_ORDER
  lea  r13, [rbx*8]
  mov  r13, [r9 + r13 * 2 + 8]
  xor  ecx, ecx
  lea  rbx, [r13 - 8]

  mov  r14, rbx

labNextParam:
  add  ecx, 1
  cmp  rcx, r15
  jnz  short labMatching

  mov  r9, __ptr64_2
  lea  r13, [rdx * 8]
  mov  rbx, r8
  mov  rax, [r9 + r13 * 2 + 8]
  mov  rdx, [r9 + r13 * 2]
  jmp  rax

labMatching:
  mov    rdi, r14
  lea    rdi, [rdi + 8]
  cmp    [rdi], 0
  cmovnz r14, rdi

  mov  rdi, [rax + rcx * 8]

  //; check nil
  mov   rsi, rdata : %VOIDPTR + elObjectOffset
  test  rdi, rdi                                              
  cmovz rdi, rsi

  mov  rdi, [rdi - elVMTOffset]
  mov  rsi, r14
  mov  rsi, [rsi]

labNextBaseClass:
  cmp  rsi, rdi
  jz   labNextParam
  mov  rdi, [rdi - elPackageOffset]
  and  rdi, rdi
  jnz  short labNextBaseClass

  add  edx, 1
  mov  r13, __ptr64_2
  lea  r9, [rdx * 8]
  mov  rbx, [r13 + r9 * 2] // ; message from overload list
  and  rbx, rbx
  jnz  labNextOverloadlist

  mov  rbx, r8
  mov  edx, __arg32_1

end

// ; xdispatchmr
// ; NOTE : __arg32_1 - message; __n_1 - arg count; __ptr32_2 - list, __n_2 - argument list offset
inline % 9FAh

  mov  r8, rbx               // r8 -> [esp]
  mov  [rsp+8], r10                      // ; saving arg0
  lea  rax, [rsp]
  mov  [rsp+16], r11                     // ; saving arg1

  mov  ecx, __n_1
  mov  r11, rcx           // r11 -> [esp+8]
  mov  r12, rdx           // r12 -> [esp+4]

  mov  rsi, [rbx + rcx * 8]   // ; get next overload list
  test rsi, rsi
  jz   labEnd

labNextList:
  xor  edx, edx
  mov  rbx, [rsi] // ; message from overload list

labNextOverloadlist:
  mov  r9, mdata : %0
  shr  ebx, ACTION_ORDER
  lea  r13, [rbx*8]
  mov  r13, [r9 + r13 * 2 + 8]
  and  ecx, ARG_MASK
  lea  rbx, [r13 - 8]
  add  ecx, 1

labNextParam:
  sub  ecx, 1
  jnz  short labMatching

  mov  rcx, r11
  mov  rbx, r8
  mov  r9, [rbx + rcx * 8]   // ; get next overload list

  lea  r13, [rdx * 8]
  mov  rax, [r9 + r13 * 2 + 8]
  mov  rdx, [r9 + r13 * 2]
  mov  r10, [rsp+8]                      // ; restore arg0
  mov  r11, [rsp+16]                     // ; restore arg1
  jmp  rax

labMatching:
  mov  rdi, [rax + rcx * 8]

  //; check nil
  mov   rsi, rdata : %VOIDPTR + elObjectOffset
  test  rdi, rdi                                              
  cmovz rdi, rsi

  mov  rdi, [rdi - elVMTOffset]
  mov  rsi, [rbx + rcx * 8]

labNextBaseClass:
  cmp  rsi, rdi
  jz   labNextParam
  mov  rdi, [rdi - elPackageOffset]
  and  rdi, rdi
  jnz  short labNextBaseClass

  mov  rcx, r11
  mov  rbx, r8
  mov  r13, [rbx + rcx * 8]   // ; get next overload list
  add  edx, 1

  lea  r9, [rdx * 8]
  mov  rbx, [r13 + r9 * 2] // ; message from overload list

  and  rbx, rbx
  jnz  labNextOverloadlist

  lea  r11, [r11 + 1]
  mov  rcx, r11
  mov  rbx, r8

  mov  rsi, [rbx + rcx * 8]   // ; get next overload list
  test rsi, rsi
  jnz  labNextList

labEnd:
  mov  rbx, r8
  mov  rdx, r12

  mov  r10, [rsp+8]                      // ; restore arg0
  mov  r11, [rsp+16]                     // ; restore arg1

end

// ; xdispatchmr
// ; NOTE : __arg32_1 - variadic message; __n_1 - arg count; __ptr32_2 - list, __n_2 - argument list offset
inline % 0AFAh

  mov  [rsp+8], r10                      // ; saving arg0
  lea  rax, [rsp + __n_2]
  mov  [rsp+16], r11                     // ; saving arg1

  mov  r10, __n_1 // [esp+12]
  mov  r11, rbx   // [esp]
  xor  ecx, ecx
  mov  r12, rcx   // [esp+8]
  mov  r9, rcx    // [esp+4]
  mov  r14, rdx   // [esp+16] 

  // ; count the number of args
  mov  rbx, rax
  mov  r8, -1
labCountParam:
  lea  rbx, [rbx+8]
  cmp  r8, [rbx]
  lea  rcx, [rcx+1]
  jnz  short labCountParam
  mov  r9, rcx

  mov  rbx, r11
  mov  rcx, r10
  mov  rsi, [rbx + rcx * 8]   // ; get next overload list
  test rsi, rsi
  jz   labEnd

labNextList:
  xor  rdx, rdx
  mov  rbx, [rsi] // ; message from overload list

labNextOverloadlist:
  mov  r8, mdata : %0
  shr  ebx, ACTION_ORDER
  lea  r13, [rbx*8]
  mov  rbx, [r8 + r13 * 2 + 8]

  lea  rbx, [rbx - 8]
  mov  r12, rbx

labNextParam:
  add  ecx, 1
  cmp  rcx, r9
  jnz  short labMatching

  mov  rcx, r10
  mov  rbx, r11
  mov  r8, [rbx + rcx * 8]   // ; get next overload list
  lea  r13, [rdx * 8]
  mov  rax, [r8 + r13 * 2 + 8]
  mov  rdx, [r8 + r13 * 2]
  mov  r10, [rsp+8]                      // ; restore arg0
  mov  r11, [rsp+16]                     // ; restore arg1
  jmp  rax

labMatching:
  mov    rsi, r12
  lea    rdi, [rsi + 8]
  cmp    [rdi], 0
  cmovnz rsi, rdi
  mov    r12, rsi

  mov  rdi, [rax + rcx * 8]

  //; check nil
  mov   rsi, rdata : %VOIDPTR + elObjectOffset
  test  rdi, rdi                                              
  cmovz rdi, rsi

  mov  rdi, [rdi - elVMTOffset]
  mov  rsi, r12
  mov  rsi, [rsi]

labNextBaseClass:
  cmp  rsi, rdi
  jz   labNextParam
  mov  rdi, [rdi - elPackageOffset]
  and  rdi, rdi
  jnz  short labNextBaseClass

  mov  rcx, r10
  mov  rbx, r11
  mov  r8, [rbx + rcx * 8]
  add  edx, 1
  lea  r13, [rdx * 8]
  mov  rbx, [r8 + r13 * 2]  // ; message from overload list
  and  rbx, rbx
  jnz  labNextOverloadlist

  lea  r10, [r10 + 1]
  mov  rbx, r11
  mov  rcx, r10

  mov  rsi, [rbx + rcx * 8]   // ; get next overload list
  test rsi, rsi
  jnz  labNextList

labEnd:
  mov  rbx, r11
  mov  rdx, r14

  mov  r10, [rsp+8]                      // ; restore arg0
  mov  r11, [rsp+16]                     // ; restore arg1

end

// ; dispatchmr
// ; NOTE : __arg32_1 - message; __n_1 - arg count; __ptr32_2 - list, __n_2 - argument list offset
inline % 0FBh

  mov  r8,  rbx
  mov  [rsp+8], r10                      // ; saving arg0
  lea  rax, [rsp + __n_2]
  mov  [rsp+16], r11                     // ; saving arg0

  mov  rsi, __ptr64_2
  xor  edx, edx
  mov  rbx, [rsi] // ; message from overload list

labNextOverloadlist:
  mov  r9, mdata : %0
  shr  ebx, ACTION_ORDER
  lea  r13, [rbx*8]
  mov  r13, [r9 + r13 * 2 + 8]
  mov  ecx, __n_1
  lea  rbx, [r13 - 8]

labNextParam:
  sub  ecx, 1
  jnz  short labMatching

  mov  r9, __ptr64_2
  lea  r13, [rdx * 8]
  mov  rbx, r8
  mov  rax, [r9 + r13 * 2 + 8] 
  mov  rdx, [r9 + r13 * 2] 
  mov  rcx, [rbx - elVMTOffset]
  jmp  [rcx + rax + 8]

labMatching:
  mov  rdi, [rax + rcx * 8]

  //; check nil
  mov   rsi, rdata : %VOIDPTR + elObjectOffset
  test  rdi, rdi                                              
  cmovz rdi, rsi

  mov  rdi, [rdi - elVMTOffset]
  mov  rsi, [rbx + rcx * 8]

labNextBaseClass:
  cmp  rsi, rdi
  jz   labNextParam
  mov  rdi, [rdi - elPackageOffset]
  and  rdi, rdi
  jnz  short labNextBaseClass

  add  rdx, 1
  mov  r13, __ptr64_2
  lea  r9, [rdx * 8]
  mov  rbx, [r13 + r9 * 2] // ; message from overload list
  and  rbx, rbx
  jnz  labNextOverloadlist

  mov  rbx, r8
  mov  edx, __arg32_1

end

// ; dispatchmr
// ; NOTE : __arg32_1 - message; __n_1 - arg count; __ptr32_2 - list, __n_2 - argument list offset
inline % 5FBh

  mov  r8,  rbx
  mov  [rsp+8], r10                      // ; saving arg0
  lea  rax, [rsp + __n_2]
  mov  [rsp+16], r11                     // ; saving arg0

  mov  rsi, __ptr64_2
  xor  edx, edx
  xor  ecx, ecx

  mov  rbx, rax
  mov  r9, -1
labCountParam:
  lea  rbx, [rbx+8]
  cmp  r9, [rbx]
  lea  rcx, [rcx+1]
  jnz  short labCountParam
  mov  r15, rcx

  mov  rbx, [rsi] // ; message from overload list

labNextOverloadlist:
  mov  r9, mdata : %0
  shr  ebx, ACTION_ORDER
  lea  r13, [rbx*8]
  mov  r13, [r9 + r13 * 2 + 8]
  xor  ecx, ecx
  lea  rbx, [r13 - 8]

  mov  r14, rbx

labNextParam:
  add  ecx, 1
  cmp  rcx, r15
  jnz  short labMatching

  mov  r9, __ptr64_2
  lea  r13, [rdx * 8]
  mov  rbx, r8
  mov  rax, [r9 + r13 * 2 + 8] 
  mov  rdx, [r9 + r13 * 2] 
  mov  rcx, [rbx - elVMTOffset]
  jmp  [rcx + rax + 8]

labMatching:
  mov    rdi, r14
  lea    rdi, [rdi + 8]
  cmp    [rdi], 0
  cmovnz r14, rdi

  mov  rdi, [rax + rcx * 8]

  //; check nil
  mov   rsi, rdata : %VOIDPTR + elObjectOffset
  test  rdi, rdi                                              
  cmovz rdi, rsi

  mov  rdi, [rdi - elVMTOffset]
  mov  rsi, r14
  mov  rsi, [rsi]

labNextBaseClass:
  cmp  rsi, rdi
  jz   labNextParam
  mov  rdi, [rdi - elPackageOffset]
  and  rdi, rdi
  jnz  short labNextBaseClass

  add  rdx, 1
  mov  r13, __ptr64_2
  lea  r9, [rdx * 8]
  mov  rbx, [r13 + r9 * 2] // ; message from overload list
  and  rbx, rbx
  jnz  labNextOverloadlist

  mov  rbx, r8
  mov  edx, __arg32_1

end

// ; dispatchmr (alt mode)
// ; NOTE : __arg32_1 - message; __n_1 - arg count; __ptr32_2 - list, __n_2 - argument list offset
inline % 6FBh

  mov  r8,  rbx
  mov  [rsp+8], r10                      // ; saving arg0
  lea  rax, [rsp + __n_2]
  mov  [rsp+16], r11                     // ; saving arg0

  mov  rsi, __ptr64_2
  xor  edx, edx
  mov  rbx, [rsi] // ; message from overload list

labNextOverloadlist:
  mov  r9, mdata : %0
  shr  ebx, ACTION_ORDER
  lea  r13, [rbx*8]
  mov  r13, [r9 + r13 * 2 + 8]
  mov  ecx, __n_1
  lea  rbx, [r13 - 8]

labNextParam:
  sub  ecx, 1
  jnz  short labMatching

  mov  r9, __ptr64_2
  lea  r13, [rdx * 8]
  mov  rbx, r8
  mov  rax, [r9 + r13 * 2 + 8] 
  mov  rdx, [r9 + r13 * 2] 
  mov  rcx, [rbx - elVMTOffset]
  mov  rdi, [rcx - elVMTSizeOffset]
  shl  rdi, 4
  lea  rcx, [rcx + rdi]
  jmp  [rcx + rax + 8]

labMatching:
  mov  rdi, [rax + rcx * 8]

  //; check nil
  mov   rsi, rdata : %VOIDPTR + elObjectOffset
  test  rdi, rdi                                              
  cmovz rdi, rsi

  mov  rdi, [rdi - elVMTOffset]
  mov  rsi, [rbx + rcx * 8]

labNextBaseClass:
  cmp  rsi, rdi
  jz   labNextParam
  mov  rdi, [rdi - elPackageOffset]
  and  rdi, rdi
  jnz  short labNextBaseClass

  add  rdx, 1
  mov  r13, __ptr64_2
  lea  r9, [rdx * 8]
  mov  rbx, [r13 + r9 * 2] // ; message from overload list
  and  rbx, rbx
  jnz  labNextOverloadlist

  mov  rbx, r8
  mov  edx, __arg32_1

end

// ; dispatchmr (alt mode)
// ; NOTE : __arg32_1 - message; __n_1 - arg count; __ptr32_2 - list, __n_2 - argument list offset
inline % 0BFBh

  mov  r8,  rbx
  mov  [rsp+8], r10                      // ; saving arg0
  lea  rax, [rsp + __n_2]
  mov  [rsp+16], r11                     // ; saving arg0

  mov  rsi, __ptr64_2
  xor  edx, edx
  xor  ecx, ecx

  mov  rbx, rax
  mov  r9, -1
labCountParam:
  lea  rbx, [rbx+8]
  cmp  r9, [rbx]
  lea  rcx, [rcx+1]
  jnz  short labCountParam
  mov  r15, rcx

  mov  rbx, [rsi] // ; message from overload list

labNextOverloadlist:
  mov  r9, mdata : %0
  shr  ebx, ACTION_ORDER
  lea  r13, [rbx*8]
  mov  r13, [r9 + r13 * 2 + 8]
  xor  ecx, ecx
  lea  rbx, [r13 - 8]

  mov  r14, rbx

labNextParam:
  add  ecx, 1
  cmp  rcx, r15
  jnz  short labMatching

  mov  r9, __ptr64_2
  lea  r13, [rdx * 8]
  mov  rbx, r8
  mov  rax, [r9 + r13 * 2 + 8] 
  mov  rdx, [r9 + r13 * 2] 
  mov  rcx, [rbx - elVMTOffset]
  mov  rdi, [rcx - elVMTSizeOffset]
  shl  rdi, 4
  lea  rcx, [rcx + rdi]
  jmp  [rcx + rax + 8]

labMatching:
  mov    rdi, r14
  lea    rdi, [rdi + 8]
  cmp    [rdi], 0
  cmovnz r14, rdi

  mov  rdi, [rax + rcx * 8]

  //; check nil
  mov   rsi, rdata : %VOIDPTR + elObjectOffset
  test  rdi, rdi                                              
  cmovz rdi, rsi

  mov  rdi, [rdi - elVMTOffset]
  mov  rsi, r14
  mov  rsi, [rsi]

labNextBaseClass:
  cmp  rsi, rdi
  jz   labNextParam
  mov  rdi, [rdi - elPackageOffset]
  and  rdi, rdi
  jnz  short labNextBaseClass

  add  rdx, 1
  mov  r13, __ptr64_2
  lea  r9, [rdx * 8]
  mov  rbx, [r13 + r9 * 2] // ; message from overload list
  and  rbx, rbx
  jnz  labNextOverloadlist

  mov  rbx, r8
  mov  edx, __arg32_1

end

// ; vcallmr
inline % 0FCh

  mov  ecx, __arg32_1
  mov  rax, [rbx - elVMTOffset]
  call [rax + rcx + 8]

end

// ; vcallmr
inline % 06FCh

  mov  rax, [rbx - elVMTOffset]
  mov  ecx, __arg32_1
  mov  rdi, [rax - elVMTSizeOffset]
  shl  rdi, 4
  lea  rax, [rax + rdi]
  call [rax + rcx + 8]

end

// ; callmr
inline %0FDh

  call __relptr32_2

end

// ; callext
inline %0FEh

#if _WIN

  mov  r9, [rsp+24]
  mov  r8, [rsp+16]
  mov  rdx, r11
  mov  rcx, r10

#elif (_LNX || _FREEBSD)

  mov  r9, [rsp+40]
  mov  r8,  [rsp+32]
  mov  rcx, [rsp+24]
  mov  rdx, [rsp+16]
  mov  rsi, r11
  mov  rdi, r10
  add  rsp, 32

#endif

  call extern __relptr32_1
  mov  rdx, rax

#if (_LNX || _FREEBSD)
  sub  rsp, 32   // ; HOTFIX : to keep compatible
#endif

end

// ; callext
inline %1FEh

  call extern __relptr32_1
  mov  rdx, rax

end

// ; callext
inline %2FEh

#if _WIN

  mov  rcx, r10

#elif (_LNX || _FREEBSD)

  mov  rdi, r10

#endif

  call extern __relptr32_1
  mov  rdx, rax

end

// ; callext
inline %3FEh

#if _WIN

  mov  rdx, r11
  mov  rcx, r10

#elif (_LNX || _FREEBSD)

  mov  rsi, r11
  mov  rdi, r10

#endif

  call extern __relptr32_1
  mov  rdx, rax

end

// ; callext
inline %4FEh

#if _WIN

  mov  r8, [rsp+16]
  mov  rdx, r11
  mov  rcx, r10

#elif (_LNX || _FREEBSD)

  mov  rdx, [rsp+16]
  mov  rsi, r11
  mov  rdi, r10

#endif

  call extern __relptr32_1
  mov  rdx, rax

end

// ; callext
inline %5FEh

#if _WIN

  mov  r9, [rsp+24]
  mov  r8, [rsp+16]
  mov  rdx, r11
  mov  rcx, r10

#elif (_LNX || _FREEBSD)

  mov  rcx, [rsp+24]
  mov  rdx, [rsp+16]
  mov  rsi, r11
  mov  rdi, r10

#endif

  call extern __relptr32_1
  mov  rdx, rax

end

// ; callext
inline %6FEh

#if _WIN

  mov  r9, [rsp+24]
  mov  r8, [rsp+16]
  mov  rdx, r11
  mov  rcx, r10

#elif (_LNX || _FREEBSD)

  mov  r8, [rsp+32]
  mov  rcx, [rsp+24]
  mov  rdx, [rsp+16]
  mov  rsi, r11
  mov  rdi, r10

#endif

  call extern __relptr32_1
  mov  rdx, rax

end

// ; callext
inline %7FEh

#if _WIN

  mov  r9, [rsp+24]
  mov  r8, [rsp+16]
  mov  rdx, r11
  mov  rcx, r10

#elif (_LNX || _FREEBSD)

  mov  r9, [rsp+40]
  mov  r8, [rsp+32]
  mov  rcx, [rsp+24]
  mov  rdx, [rsp+16]
  mov  rsi, r11
  mov  rdi, r10

#endif

  call extern __relptr32_1
  mov  rdx, rax

end

// VEH_HANDLER() 
procedure % VEH_HANDLER

#if _WIN

  mov  r10, rdx
  mov  rdx, rax   // ; set exception code
  mov  rax, [data : % CORE_SINGLE_CONTENT]
  jmp  rax

#elif (_LNX || _FREEBSD)

  mov  r10, rdx
  mov  rdx, rax   // ; set exception code
  mov  rax, [data : % CORE_SINGLE_CONTENT]
  jmp  rax

#endif

end
