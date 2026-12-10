% ColecoXT static translator: Z80 instruction terms -> 8086 assembly (NASM).
%
% Register mapping (fixed for the whole program):
%   A=AL  B=CH C=CL  D=DH E=DL  H=BH L=BL   Z80 SP = 8086 SP
%   DS = SS = 64 KB Z80 address space, so (HL) is simply [bx]
%   ES = address table: word at ES:(2*z80addr mod 64K) = 8086 code address
%        (computed without touching flags as [bp+si] with BP = SI)
%   AH, SI, DI, BP are scratch. Z80 flags live in the 8086 FLAGS register:
%   S=SF Z=ZF H=AF C=CF; P is parity (PF) after logic ops. N is not kept.
%
% Input facts (one file per game, written by export_pl.py):
%   insn(Addr, Size, Term)   needed(Addr, Flags)   through(Addr, Flags)
%   fimage(Addr)             PUSH AF whose flags matter later
%   ret_unique(Addr, Target) poll(Addr)   tentry(Addr)   entry(Addr)
%   rst_vector(N, Addr)
%
% For each instruction the template gives the 8086 code, the Z80 flags
% the code clobbers, and the Z80 flags it provides correctly. The
% generic wrapper then protects flags that must pass through unchanged.

:- use_module(library(lists)).
:- dynamic wait_loop/1, hand/1, near/1, port_c/2, block_idiom/3, fill_idiom/2, vwb_idiom/2, vset_idiom/3, guard_pc/1, ram_entry/1, interp_stub/1, ram_base/1, mirror_pc/1, cur_mirror/1, p_kind/2, n_kind/2, tconflict/2, nmi_entry/1, push_raw/1, push_mixed/1, executed/1, cur_thru/1, insn/3, needed/2, through/2, fimage/1, ret_unique/2, poll/1, poll_live/1,
           tentry/1, entry/1, rst_vector/2, err/2, dropped/1.

reg(a, al). reg(b, ch). reg(c, cl). reg(d, dh). reg(e, dl). reg(h, bh). reg(l, bl).
pair(bc, cx). pair(de, dx). pair(hl, bx). pair(sp, sp). pair(ix, di).
% IY lives in memory (rt_iy); IX is DI so (IX+d) is the native [di+d]

hex(N, H) :- format(atom(H), '0x~|~`0t~16r~4+', [N]).
lbl(N, L) :- format(atom(L), 'z_~|~`0t~16r~4+', [N]).
loc(P, N, L) :- format(atom(L), '~w_~|~`0t~16r~4+', [P, N]).

cond(nz, jnz, jz). cond(z, jz, jnz). cond(nc, jnc, jc). cond(c, jc, jnc).
cond(p, jns, js). cond(m, js, jns).
cond_flag(nz, 'Z'). cond_flag(z, 'Z'). cond_flag(nc, 'C'). cond_flag(c, 'C').
cond_flag(p, 'S'). cond_flag(m, 'S'). cond_flag(po, 'P'). cond_flag(pe, 'P').

% ---- operands -------------------------------------------------------
% op8(Term, Pre, Operand): Pre = setup lines, Operand = NASM operand text
op8(r(R), [], O) :- reg(R, O).
% a pointer access seen reaching another RAM mirror: canonical address in SI
op8(M, Pre, 'byte [si]') :- cur_mirror(A), mirror_addr(M, P0), !,
    canon_si(A, CS), append(P0, CS, Pre).
op8(m(hl), [], 'byte [bx]').
op8(m(bc), ['mov si, cx'], 'byte [si]').
op8(m(de), ['mov si, dx'], 'byte [si]').
op8(mi(N0), [], O) :- canon(N0, N), hex(N, H), format(atom(O), 'byte [~w]', [H]).
op8(imm(N), [], H) :- hex(N, H).
op8(m(ix, D), [], O) :- disp(D, DS), format(atom(O), 'byte [di~w]', [DS]).
op8(m(iy, D), ['mov si, [cs:rt_iy]'], O) :- disp(D, DS), format(atom(O), 'byte [si~w]', [DS]).

mirror_addr(m(hl), ['mov si, bx']).
mirror_addr(m(bc), ['mov si, cx']).
mirror_addr(m(de), ['mov si, dx']).
mirror_addr(m(ix, D), [L]) :- disp(D, DS), format(atom(L), 'lea si, [di~w]', [DS]).
mirror_addr(m(iy, D), ['mov si, [cs:rt_iy]', L]) :- disp(D, DS), format(atom(L), 'lea si, [si~w]', [DS]).

ram_addr(N) :- N >= 0x6000, N < 0x8000.
% a free corner of the Z80 space for runtime state: outside the RAM copy
% and the VRAM (2000h-5FFFh)
scratch(S) :- ram_base(RB), ( RB >= 0x6400 -> S = 0x6000 ; S = 0x7e00 ).   % 512 bytes
% RAM: 1 KB repeated over 6000h-7FFFh, kept once at ram_base
canon(N, C) :- N >= 0x6000, N < 0x8000, ram_base(B), !, C is B + ((N - B) /\ 0x3FF).
canon(N, N).
canon_sp(N, C) :- N > 0x6000, N =< 0x8000, !, N1 is N - 1, canon(N1, C1), C is C1 + 1.
canon_sp(N, N).
hl_step(outi, '+1'). hl_step(ini, '+1'). hl_step(cpi, '+1'). hl_step(cpd, '-1').
hl_wrap(A, St, C0, C) :-
    canon_l(A, mc1, CS), format(atom(L), 'lea bx, [bx~w]', [St]),
    append([['lahf', 'mov [cs:rt_hlsave], bx', 'mov si, bx'], CS, ['mov bx, si', 'sahf'], C0,
            ['mov bx, [cs:rt_hlsave]', L]], C).
% the same, and a store outside RAM goes to a scratch byte (lost, as on the console),
% kept away from the RAM copy and from the VRAM at 2000h-5FFFh
canon_g(A, ['mov bp, si', 'and bp, 0xe000', 'cmp bp, 0x6000', J1, 'mov ah, [si]', SW,
            SS, J2, L1c, S, 'and si, 0x3ff', O, L2c]) :-
    scratch(Scr), hex(Scr, SH), format(atom(SW), 'mov [~w], ah', [SH]), format(atom(SS), 'mov si, ~w', [SH]),
    loc(mg, A, L1), loc(mh, A, L2), format(atom(J1), 'je short ~w', [L1]), format(atom(J2), 'jmp short ~w', [L2]),
    format(atom(L1c), '~w:', [L1]), format(atom(L2c), '~w:', [L2]),
    ram_base(B), hex(B, BH), format(atom(S), 'sub si, ~w', [BH]), format(atom(O), 'add si, ~w', [BH]).
canon_l(A, P, ['mov bp, si', 'and bp, 0xe000', 'cmp bp, 0x6000', J, S, 'and si, 0x3ff', O, LL]) :-
    loc(P, A, L), format(atom(J), 'jne short ~w', [L]), format(atom(LL), '~w:', [L]),
    ram_base(B), hex(B, BH), format(atom(S), 'sub si, ~w', [BH]), format(atom(O), 'add si, ~w', [BH]).
% SI = canonical(SI); flags are kept when anything may still read them
canon_si(A, Code) :-
    ( guard_pc(A) -> canon_g(A, C0) ; canon_l(A, mc, C0) ),
    (   cur_flags_free -> Code = C0
    ;   append([['SAVEF rt_cv_ah, rt_cv_of'], C0, ['RESTF rt_cv_ah, rt_cv_of']], Code) ).
cur_flags_free :- cur_thru([]), insn_cur(T), \+ flag_input(T).
flag_input(alu(adc, _)). flag_input(alu(sbc, _)). flag_input(cb(rl, _)). flag_input(cb(rr, _)).
insn_cur(T) :- cur_mirror(A), insn(A, _, T).

disp(D, S) :- D >= 0, !, format(atom(S), '+~w', [D]).
disp(D, S) :- format(atom(S), '~w', [D]).

% ---- templates: tr(Addr, Term, Needed, Code, Clob, Prov) ------------
% a routine written by hand for this game (hand.pl and hand.asm in the build
% folder): its entry jumps there; the hand code leaves through labels of
% the translation with the Z80 state exactly as the translation has it
tr(A, _, _, [J], [], []) :- hand(A), !, lbl(A, L), atom_concat(z_, R, L), atom_concat(h_, R, H),
    format(atom(J), 'jmp ~w', [H]).
% instructions seen reaching another RAM mirror (see canon below)
tr(A, T, N, C, Cl, Pr) :- mirror_pc(A), mirror_tr(A, T, N, C, Cl, Pr), !.
% a VRAM fill loop (see export_pl.py): one block, then on at its LD A,D
tr(A, _, _, ['call rt_fill_vd', J], ['S','Z','H','P','C'], []) :- fill_idiom(A, E), !,
    lbl(E, EL), format(atom(J), 'jmp ~w', [EL]).
% a byte to VRAM at DE (see export_pl.py): one call, then on at its RET
tr(A, _, _, ['call rt_vwb_de', J], ['S','Z','H','P','C'], ['S','Z','H','P','C']) :- vwb_idiom(A, E), !,
    lbl(E, EL), format(atom(J), 'jmp ~w', [EL]).
% a VRAM address set from DE or HL (see export_pl.py): one call, then on
tr(A, _, _, [Call, J], [], []) :- vset_idiom(A, E, P), !,
    format(atom(Call), 'call rt_vset_~w', [P]), lbl(E, EL), format(atom(J), 'jmp ~w', [EL]).
% OUTI/INI looping on itself (see export_pl.py): OTIR/INIR
tr(A, block(B), N, C, Cl, Pr) :- block_idiom(A, R, _), memberchk(B, [outi, ini]), !, tr(A, block(R), N, C, Cl, Pr).
% port in C known at translation time: the VDP data port needs no decoding
tr(A, block(otir), _, ['call rt_otir_vd'], ['S','Z','H','P','C'], ['S','Z','C']) :- vdp_data_c(A), !.
tr(A, block(inir), _, ['call rt_inir_vd'], ['S','Z','H','P','C'], ['S','Z','C']) :- vdp_data_c(A), !.
tr(A, block(outi), _, ['call rt_outi_vd'], ['S','Z','H','P','C'], ['S','Z','C']) :- vdp_data_c(A), !.
tr(A, out_c(r(R)), _, Code, ['S','Z','H','P','C'], []) :- port_c(A, P), !,
    (   R == a -> Pre = [], Post = []
    ;   reg(R, X), format(atom(L), 'mov al, ~w', [X]), Pre = ['mov [cs:rt_tsa], al', L], Post = ['mov al, [cs:rt_tsa]']
    ),
    port_out(P, O, _), append([Pre, [O], Post], Code).
tr(A, in_c(r(a)), _, [L, 'test al, al'], ['S','Z','H','P','C'], ['S','Z','P']) :- port_c(A, P), !, port_in(P, L).
vdp_data_c(A) :- port_c(A, P), P >= 0xA0, P =< 0xBF, P /\ 1 =:= 0.

mirror_tr(A, block(B), N, C, Cl, Pr) :- memberchk(B, [ldir, ldi, lddr, ldd]), !,
    ldx(A, m(B), N, C, Cl, Pr).
% single-pointer block instructions on HL: run on the canonical copy, then
% give HL back its own value moved by the same step
mirror_tr(A, T, N, C, Cl, Pr) :-
    ( T = block(B), hl_step(B, St) ; memberchk(T, [rld, rrd]), St = '+0' ), !,
    retract(mirror_pc(A)),
    ( tr(A, T, N, C0, Cl, Pr) -> assertz(mirror_pc(A)) ; assertz(mirror_pc(A)), fail ),
    hl_wrap(A, St, C0, C).
tr(_, nop, _, [], [], []).

tr(_, im, _, [], [], []).

tr(_, ld(D, S), _, Code, [], []) :- ld(D, S, Code).

tr(_, alu(Op, Src), Need, Code, ['S','Z','H','P','C'], Prov) :-
    alu86(Op, I, Prov0), op8(Src, Pre, O),
    format(atom(L), '~w al, ~w', [I, O]), append(Pre, [L], Code0),
    (   memberchk('H', Need), member(Op-Fix, [and-'or ah, 0x10', or-'and ah, 0xef', xor-'and ah, 0xef'])
    ->  % the 8086 leaves AF undefined after logic ops; the Z80 sets H to 1 (AND) or 0
        append(Code0, ['lahf', Fix, 'sahf'], Code), Prov = ['H' | Prov0]
    ;   Code = Code0, Prov = Prov0
    ).
tr(_, inc(X), _, Code, ['S','Z','H','P'], ['S','Z','H','P']) :-
    op8(X, Pre, O), format(atom(L), 'inc ~w', [O]), append(Pre, [L], Code).
tr(_, dec(X), _, Code, ['S','Z','H','P'], ['S','Z','H','P']) :-
    op8(X, Pre, O), format(atom(L), 'dec ~w', [O]), append(Pre, [L], Code).

tr(_, inc16(rp(hl)), _, ['lea bx, [bx+1]'], [], []).
tr(_, dec16(rp(hl)), _, ['lea bx, [bx-1]'], [], []).
tr(_, inc16(rp(ix)), _, ['lea di, [di+1]'], [], []) :- !.
tr(_, dec16(rp(ix)), _, ['lea di, [di-1]'], [], []) :- !.
tr(_, inc16(rp(iy)), _, ['mov si, [cs:rt_iy]', 'lea si, [si+1]', 'mov [cs:rt_iy], si'], [], []) :- !.
tr(_, dec16(rp(iy)), _, ['mov si, [cs:rt_iy]', 'lea si, [si-1]', 'mov [cs:rt_iy], si'], [], []) :- !.
tr(_, addix(IX, rp(R)), Need, Code, ['S','Z','H','P','C'], ['C','H']) :-
    memberchk('H', Need),
    ( R == IX -> Lo = bl, Hi = bh ; member(R-Lo-Hi, [bc-cl-ch, de-dl-dh]) ), !,
    format(atom(L1), 'add bl, ~w', [Lo]), format(atom(L2), 'adc bh, ~w', [Hi]),
    (   IX == ix -> Code = ['xchg di, bx', L1, L2, 'xchg di, bx']
    ;   Code = ['mov si, [cs:rt_iy]', 'xchg si, bx', L1, L2, 'xchg si, bx', 'mov [cs:rt_iy], si']
    ).
tr(_, addix(IX, rp(sp)), Need, Code, ['S','Z','H','P','C'], ['C','H']) :-
    memberchk('H', Need), !,
    Add = ['mov [cs:rt_tmpw], sp', 'add bl, [cs:rt_tmpw]', 'adc bh, [cs:rt_tmpw+1]'],
    (   IX == ix -> append([['xchg di, bx'], Add, ['xchg di, bx']], Code)
    ;   append([['mov si, [cs:rt_iy]', 'xchg si, bx'], Add, ['xchg si, bx', 'mov [cs:rt_iy], si']], Code)
    ).
tr(_, addix(ix, rp(R)), _, [L], ['S','Z','H','P','C'], ['C']) :-
    ( R == ix -> P = di ; pair(R, P) ), format(atom(L), 'add di, ~w', [P]).
tr(_, addix(iy, rp(R)), _, ['mov si, [cs:rt_iy]', L, 'mov [cs:rt_iy], si'],
   ['S','Z','H','P','C'], ['C']) :-
    ( R == iy -> P = si ; pair(R, P) ), format(atom(L), 'add si, ~w', [P]).
tr(_, push(iy), _, ['push word [cs:rt_iy]'], [], []) :- !.
tr(_, pop(iy), _, ['pop word [cs:rt_iy]'], [], []) :- !.
tr(_, ex_sp_ix(ix), _, ['mov si, sp', 'xchg di, [si]'], [], []).
tr(_, ex_sp_ix(iy), _, ['mov si, sp', 'mov bp, [cs:rt_iy]', 'xchg bp, [si]',
                         'mov [cs:rt_iy], bp'], [], []).
tr(_, jp_ix(ix), _, ['mov si, di', 'mov bp, di', 'jmp word [es:bp+si]'], [], []).
tr(_, jp_ix(iy), _, ['mov si, [cs:rt_iy]', 'mov bp, si', 'jmp word [es:bp+si]'], [], []).
tr(_, inc16(rp(R)), _, [L1, L2], [], []) :-
    R \= hl, pair(R, P), format(atom(L1), 'mov si, ~w', [P]),
    format(atom(L2), 'lea ~w, [si+1]', [P]).
tr(_, dec16(rp(R)), _, [L1, L2], [], []) :-
    R \= hl, pair(R, P), format(atom(L1), 'mov si, ~w', [P]),
    format(atom(L2), 'lea ~w, [si-1]', [P]).
% ADD HL,rr as two byte adds: the high-byte ADC gives C and also H
% (carry out of bit 11), exactly as the Z80 defines them
tr(_, addhl(rp(R)), _, [L1, L2], ['S','Z','H','P','C'], ['C','H']) :-
    member(R-Lo-Hi, [bc-cl-ch, de-dl-dh, hl-bl-bh]), !,
    format(atom(L1), 'add bl, ~w', [Lo]), format(atom(L2), 'adc bh, ~w', [Hi]).
tr(_, addhl(rp(R)), _, [L], ['S','Z','H','P','C'], ['C']) :-
    pair(R, P), format(atom(L), 'add bx, ~w', [P]).
tr(_, adchl(rp(R)), _, [L], ['S','Z','H','P','C'], ['S','Z','P','C']) :-
    R \= sp, pair(R, P), format(atom(L), 'adc bx, ~w', [P]).
tr(_, sbchl(rp(R)), _, [L], ['S','Z','H','P','C'], ['S','Z','P','C']) :-
    R \= sp, pair(R, P), format(atom(L), 'sbb bx, ~w', [P]).

tr(_, rot(rlca), _, ['rol al, 1'], ['C','P'], ['C']).
tr(_, rot(rrca), _, ['ror al, 1'], ['C','P'], ['C']).
tr(_, rot(rla), _, ['rcl al, 1'], ['C','P'], ['C']).
tr(_, rot(rra), _, ['rcr al, 1'], ['C','P'], ['C']).
tr(_, cpl, Need, Code, Clob, Prov) :-
    (   memberchk('H', Need)
    ->  Code = ['not al', 'lahf', 'or ah, 0x10', 'sahf'], Clob = ['H'], Prov = ['H']
    ;   Code = ['not al'], Clob = [], Prov = []
    ).
tr(_, scf, _, ['stc'], ['C'], ['C']).
tr(_, ccf, _, ['cmc'], ['C'], ['C']).
tr(_, neg, _, ['neg al'], ['S','Z','H','P','C'], ['S','Z','H','P','C']).
% DAA after an addition is the 8086 DAA, after a subtraction it is DAS
tr(A, daa, _, [I], ['S','Z','H','P','C'], ['S','Z','P','C']) :-
    (   n_kind(A, [add]) -> I = 'daa'
    ;   n_kind(A, [sub]) -> I = 'das'
    ;   throw(unsupported(daa_unknown_n))
    ).
tr(_, ld_a_r, _, ['call rt_ld_a_r'], ['S','Z','H','P','C'], ['S','Z','P']).
tr(_, ld_i_a, _, ['mov [cs:rt_i], al'], [], []).
tr(_, ld_a_i, _, ['mov al, [cs:rt_i]', 'call rt_iff_flags'], ['S','Z','H','P','C'], ['S','Z','P']).
tr(_, di, _, ['mov byte [cs:rt_iff], 0'], [], []).
tr(_, ei, _, ['mov byte [cs:rt_iff], 1'], [], []).
% block compares/moves: P/V says BC is not zero; the runtime puts it in OF
tr(_, block(cpi), _, ['call rt_cpi'], ['S','Z','H','P'], ['S','Z','P']).
tr(_, block(cpd), _, ['call rt_cpd'], ['S','Z','H','P'], ['S','Z','P']).
tr(_, rld, _, ['call rt_rld'], ['S','Z','H','P'], ['S','Z','P']).
tr(_, rrd, _, ['call rt_rrd'], ['S','Z','H','P'], ['S','Z','P']).
tr(_, block(ini), _, ['call rt_ini'], ['S','Z','H','P','C'], ['S','Z','C']).
tr(_, block(inir), _, ['call rt_inir'], ['S','Z','H','P','C'], ['S','Z','C']).

% shifts set S Z P C exactly like the Z80
tr(_, cb(Op, X), _, Code, ['S','Z','H','P','C'], ['S','Z','P','C']) :-
    member(Op-I, [sla-shl, sra-sar, srl-shr]),
    op8(X, Pre, O), format(atom(L), '~w ~w, 1', [I, O]), append(Pre, [L], Code).
% rotates only set C on the 8086; add a Z/S/P fix-up when needed
tr(A, cb(Op, X), Need, Code, Clob, Prov) :-
    member(Op-I, [rlc-rol, rrc-ror, rl-rcl, rr-rcr]),
    op8(X, Pre, O), format(atom(L), '~w ~w, 1', [I, O]),
    (   intersection(Need, ['S','Z','P'], [])
    ->  append(Pre, [L], Code), Clob = ['C','P'], Prov = ['C']
    ;   test_keep_c(A, O, Fix), append([Pre, [L], Fix], Code),
        Clob = ['S','Z','H','P','C'], Prov = ['S','Z','P','C']
    ).
tr(_, bit(N, X), _, Code, ['S','Z','H','P','C'], Prov) :-
    Prov = ['S','Z','P'],   % S: bit 7 of (X and mask), as on the Z80
    M is 1 << N, op8(X, Pre, O), hex(M, H),
    format(atom(L), 'test ~w, ~w', [O, H]), append(Pre, [L], Code).
tr(_, res(N, X), _, Code, ['S','Z','H','P','C'], []) :-
    M is \(1 << N) /\ 255, op8(X, Pre, O), hex(M, H),
    format(atom(L), 'and ~w, ~w', [O, H]), append(Pre, [L], Code).
tr(_, set(N, X), _, Code, ['S','Z','H','P','C'], []) :-
    M is 1 << N, op8(X, Pre, O), hex(M, H),
    format(atom(L), 'or ~w, ~w', [O, H]), append(Pre, [L], Code).

tr(_, ex_de_hl, _, ['xchg bx, dx'], [], []).
tr(_, ex_sp_hl, _, ['mov si, sp', 'xchg bx, [si]'], [], []).
tr(_, exx, _, ['xchg cx, [cs:rt_alt_bc]', 'xchg dx, [cs:rt_alt_de]',
               'xchg bx, [cs:rt_alt_hl]'], [], []).
tr(_, ex_af, _, ['xchg al, [cs:rt_alt_a]', 'lahf', 'xchg ah, [cs:rt_alt_f]', 'sahf'],
   [], []).

% PUSH/POP keep the Z80 memory layout: F at SP, A at SP+1
tr(A, push(af), _, ['lahf', 'xchg al, ah', 'push ax', 'xchg al, ah'], [], []) :-
    push_mixed(A), !.
tr(A, push(af), _, Code, [], []) :- push_raw(A), !,
    % F is still the exact byte last popped by POP AF (may be data)
    Code = ['mov ah, al', 'mov al, [cs:rt_fraw]', 'push ax', 'mov al, ah'].
tr(A, push(af), _, Code, [], []) :-
    (   fimage(A)
    ->  Code = ['lahf', 'xchg al, ah', 'push ax', 'xchg al, ah']
    ;   Code = ['mov ah, al', 'push ax']
    ).
tr(A, pop(af), _, Code, Clob, Prov) :-
    (   needed(A, N), N \= []
    ->  Code = ['pop ax', 'mov [cs:rt_fraw], al', 'xchg al, ah', 'sahf'],
        Clob = ['S','Z','H','P','C'], Prov = ['S','Z','H','P','C']
    ;   Code = ['pop ax', 'mov [cs:rt_fraw], al', 'mov al, ah'], Clob = [], Prov = []
    ).
tr(_, push(R), _, [L], [], []) :- R \= af, pair(R, P), format(atom(L), 'push ~w', [P]).
tr(_, pop(R), _, [L], [], []) :- R \= af, pair(R, P), format(atom(L), 'pop ~w', [P]).

% I/O goes to the runtime; runtime calls may change any flag
% port routines are reached with the return address in BP (no stack:
% some games read the free area below SP, e.g. as a random seed)
tr(_, out_n(N), _, [L], Clob, []) :- port_out(N, L, Clob).
tr(_, in_n(N), _, [L], ['S','Z','H','P','C'], []) :- port_in(N, L).
% runtime routines are reached with the return address in BP: no stack
link_all(A, Ls, Out) :- link_all(A, 0, Ls, Out).
link_all(_, _, [], []).
link_all(A, K, [L | Ls], Out) :-
    (   sub_atom(L, 0, 8, _, 'call rt_'), sub_atom(L, 5, _, 0, R)
    ->  loc(lk, A, L0), format(atom(RL), '~w_~w', [L0, K]), K1 is K + 1,
        format(atom(M), 'mov bp, ~w', [RL]), format(atom(J), 'jmp ~w', [R]), format(atom(C), '~w:', [RL]),
        Out = [M, J, C | Rest]
    ;   K1 = K, Out = [L | Rest]
    ),
    link_all(A, K1, Ls, Rest).
tr(_, out_c(r(a)), _, ['call rt_out_cl'], ['S','Z','H','P','C'], []).
tr(_, out_c(r(R)), _, ['mov [cs:rt_tsa], al', L, 'call rt_out_cl', 'mov al, [cs:rt_tsa]'], ['S','Z','H','P','C'], []) :-
    R \= a, reg(R, X), format(atom(L), 'mov al, ~w', [X]).
tr(_, out_c(zero), _, ['mov [cs:rt_tsa], al', 'mov al, 0', 'call rt_out_cl', 'mov al, [cs:rt_tsa]'], ['S','Z','H','P','C'], []).
tr(_, in_c(r(a)), _, ['call rt_in_cl', 'test al, al'], ['S','Z','H','P','C'], ['S','Z','P']).
tr(_, in_c(r(R)), _, ['mov [cs:rt_tsa], al', 'call rt_in_cl', L, 'mov al, [cs:rt_tsa]', T], ['S','Z','H','P','C'], ['S','Z','P']) :-
    R \= a, reg(R, X), format(atom(L), 'mov ~w, al', [X]), format(atom(T), 'test ~w, ~w', [X, X]).
tr(_, in_c(f), _, ['mov [cs:rt_tsa], al', 'call rt_in_cl', 'test al, al', 'mov al, [cs:rt_tsa]'], ['S','Z','H','P','C'], ['S','Z','P']).
tr(_, block(cpir), _, ['call rt_cpir'], ['S','Z','H','P'], ['S','Z']).
% OUTI; JR NZ,$-2 (and INI) is OTIR (INIR): one runtime loop; the JR after
% it then finds Z=1 and falls through

tr(_, block(outi), _, ['call rt_outi'], ['S','Z','H','P','C'], ['S','Z','C']).
tr(_, block(otir), _, ['call rt_otir'], ['S','Z','H','P','C'], ['S','Z','C']).
% DI holds IX: swap it with DE around the string move. ES is not saved on
% the stack: an LDIR can overwrite the free stack area below SP
% block moves seen reaching another RAM mirror: byte loop, inline and
% without the stack (an LDIR may be clearing the very stack area)
tr(A, block(m(B)), _, Code, [], []) :- !,
    ( memberchk(B, [ldir, ldi]) -> St = '+1' ; St = '-1' ),
    canon_l(A, mc1, C1), canon_l(A, mc2, C2), loc(ml, A, LP), loc(md, A, LD),
    format(atom(LPc), '~w:', [LP]), format(atom(LDc), '~w:', [LD]),
    format(atom(I1), 'lea bx, [bx~w]', [St]), format(atom(I2), 'lea dx, [si~w]', [St]),
    format(atom(J1), 'jcxz ~w', [LD]), format(atom(J2), 'jmp ~w', [LP]),
    Body = [['mov si, bx'], C1, ['mov ah, [si]', 'mov si, dx'], C2,
            ['mov [si], ah', I1, 'mov si, dx', I2, 'mov si, cx', 'lea cx, [si-1]']],
    (   memberchk(B, [ldir, lddr])
    ->  append([['lahf', 'mov [cs:rt_fsave], ah', LPc] | Body], [[J1, J2, LDc, 'mov ah, [cs:rt_fsave]', 'sahf']], Parts)
    ;   append([['lahf', 'mov [cs:rt_fsave], ah'] | Body], [['mov ah, [cs:rt_fsave]', 'sahf']], Parts)
    ),
    append(Parts, Code).
tr(A, block(ldir), N, C, Cl, Pr) :- !, ldx(A, ldir0, N, C, Cl, Pr).
tr(_, block(ldir0), _, ['mov si, ds', 'mov es, si', 'mov si, bx', 'xchg di, dx',
                       'rep movsb', 'xchg di, dx', 'mov es, [cs:rt_tseg]', 'mov bx, si'], [], []).
tr(A, block(ldi), N, C, Cl, Pr) :- !, ldx(A, ldi0, N, C, Cl, Pr).
tr(_, block(ldi0), _, ['mov si, ds', 'mov es, si', 'mov si, bx', 'xchg di, dx',
                      'movsb', 'xchg di, dx', 'mov es, [cs:rt_tseg]', 'mov bx, si',
                      'mov si, cx', 'lea cx, [si-1]'], [], []).
tr(A, block(lddr), N, C, Cl, Pr) :- !, ldx(A, lddr0, N, C, Cl, Pr).
tr(_, block(lddr0), _, ['mov si, ds', 'mov es, si', 'mov si, bx', 'xchg di, dx', 'std',
                       'rep movsb', 'cld', 'xchg di, dx', 'mov es, [cs:rt_tseg]', 'mov bx, si'], [], []).
tr(A, block(ldd), N, C, Cl, Pr) :- !, ldx(A, ldd0, N, C, Cl, Pr).
tr(_, block(ldd0), _, ['mov si, ds', 'mov es, si', 'mov si, bx', 'xchg di, dx', 'std',
                      'movsb', 'cld', 'xchg di, dx', 'mov es, [cs:rt_tseg]', 'mov bx, si',
                      'mov si, cx', 'lea cx, [si-1]'], [], []).

% ---- control flow ---------------------------------------------------
tr(_, jp(T), _, [L], [], []) :- target(T, TL), format(atom(L), 'jmp ~w', [TL]).
% a target close enough for an 8086 short jump (known after a first build)
tr(A, jpc(C, T), _, [L], [], []) :- near(A), !,
    cond_at(A, C, J, _), target(T, TL), format(atom(L), '~w ~w', [J, TL]).
tr(A, djnz(T), _, ['dec ch', L], [], []) :- near(A), cur_thru(Thru), intersection(Thru, ['S','Z','H','P'], []), !,
    target(T, TL), format(atom(L), 'jnz ~w', [TL]).
tr(A, jpc(C, T), _, [L1, L2, S], [], []) :-
    cond_at(A, C, _, Inv), target(T, TL), loc(s, A, SL),
    format(atom(L1), '~w short ~w', [Inv, SL]), format(atom(L2), 'jmp ~w', [TL]),
    format(atom(S), '~w:', [SL]).
tr(A, djnz(T), _, Code, [], []) :-
    target(T, TL), loc(s, A, SL),
    format(atom(L1), 'jz short ~w', [SL]), format(atom(L2), 'jmp ~w', [TL]),
    format(atom(S), '~w:', [SL]),
    cur_thru(Thru),
    (   intersection(Thru, ['S','Z','H','P'], [])
    ->  Code = ['dec ch', L1, L2, S]
    ;   Code = ['lahf', 'dec ch', L1, 'sahf', L2, S, 'sahf']   % keep flags on both paths
    ).
tr(A, call(T), _, Code, [], []) :- call_code(A, T, Code).
tr(A, rst(N), _, Code, [], []) :- rst_vector(N, T), call_code(A, T, Code).
tr(A, callc(C, T), _, Code, [], []) :-
    cond_at(A, C, _, Inv), loc(s, A, SL), call_code(A, T, CC),
    format(atom(L1), '~w short ~w', [Inv, SL]), format(atom(S), '~w:', [SL]),
    append([[L1], CC, [S]], Code).
tr(A, ret, _, Code, [], []) :- ret_code(A, Code).
tr(A, retn, _, Code, [], []) :- ret_code(A, Code).
tr(A, retc(C), _, Code, [], []) :-
    cond_at(A, C, _, Inv), loc(s, A, SL), ret_code(A, RC),
    format(atom(L1), '~w short ~w', [Inv, SL]), format(atom(S), '~w:', [SL]),
    append([[L1], RC, [S]], Code).
tr(_, jp_hl, _, ['mov si, bx', 'mov bp, bx', 'jmp word [es:bp+si]'], [], []).
% HALT: the runtime waits for the frame interrupt (drawing frames meanwhile)
tr(A, halt, _, [L3, 'jmp rt_halt_wait'], [], []) :-
    insn(A, Sz, _), Nx is (A + Sz) /\ 0xFFFF, hex(Nx, NH), format(atom(L3), 'mov si, ~w', [NH]).

call_code(A, T, ['mov si, ' + NH, 'push si', 'jmp ' + TL]) :-
    target(T, TL), insn(A, Sz, _), Nx is (A + Sz) /\ 0xFFFF, hex(Nx, NH).
ret_code(A, ['pop si' | L]) :-
    (   ret_unique(A, T) -> target(T, TL), format(atom(J), 'jmp ~w', [TL]), L = [J]
    ;   L = ['mov bp, si', 'jmp word [es:bp+si]']   % table entry at ES:2*addr
    ).

target(T, L) :- insn(T, _, _), !, lbl(T, L).
% anything else (code in RAM, or data decoded as code): the interpreter
target(T, L) :- istub(T, L).
istub(T, L) :- format(atom(L), 'zi_~|~`0t~16r~4+', [T]),
    ( interp_stub(T) -> true ; assertz(interp_stub(T)) ).

ld(r(D), r(S), [L]) :- !, reg(D, RD), reg(S, RS), format(atom(L), 'mov ~w, ~w', [RD, RS]).
% SP from a register: moved into the canonical RAM window at run time
ld(rp(sp), rp(hl), ['mov si, bx', 'call rt_canon_sp']) :- !.
ld(rp(sp), rp(ix), ['mov si, di', 'call rt_canon_sp']) :- !.
ld(rp(sp), rp(iy), ['mov si, [cs:rt_iy]', 'call rt_canon_sp']) :- !.
ld(rp(sp), imm16(N0), [L]) :- !, canon_sp(N0, N), hex(N, H), format(atom(L), 'mov sp, ~w', [H]).
ld(rp(iy), imm16(N), [L]) :- !, hex(N, H), format(atom(L), 'mov word [cs:rt_iy], ~w', [H]).
ld(rp(iy), mw(N0), [L1, 'mov [cs:rt_iy], si']) :- !, canon(N0, N), hex(N, H), format(atom(L1), 'mov si, [~w]', [H]).
ld(mw(N), _, ['; store outside RAM: ignored']) :- \+ ram_addr(N), N \== 0x5fff, !.
ld(mw(N0), rp(iy), ['mov si, [cs:rt_iy]', L2]) :- !, canon(N0, N), hex(N, H), format(atom(L2), 'mov [~w], si', [H]).
ld(rp(R), imm16(N), [L]) :- !, pair(R, P), hex(N, H), format(atom(L), 'mov ~w, ~w', [P, H]).
ld(rp(sp), mw(N0), ['mov si, ' + H, 'mov si, [si]', 'call rt_canon_sp']) :- !, canon(N0, N), hex(N, H).
ld(rp(R), mw(N0), [L]) :- !, canon(N0, N), pair(R, P), hex(N, H), format(atom(L), 'mov ~w, [~w]', [P, H]).
ld(mw(N0), rp(R), [L]) :- !, canon(N0, N), pair(R, P), hex(N, H), format(atom(L), 'mov [~w], ~w', [H, P]).
% absolute stores outside RAM are lost on the console
ld(mi(N), _, ['; store outside RAM: ignored']) :- \+ ram_addr(N), !.
ld(D, S, Code) :-
    op8(D, P1, OD), op8(S, P2, OS), append(P1, P2, Pre),
    (   D = r(_) -> format(atom(L), 'mov ~w, ~w', [OD, OS])
    ;   S = r(_) -> format(atom(L), 'mov ~w, ~w', [OD, OS])
    ;   format(atom(L), 'mov ~w, ~w', [OD, OS])
    ),
    append(Pre, [L], Code).

alu86(add, add, ['S','Z','H','P','C']).
alu86(adc, adc, ['S','Z','H','P','C']).
alu86(sub, sub, ['S','Z','H','P','C']).
alu86(sbc, sbb, ['S','Z','H','P','C']).
alu86(cp, cmp, ['S','Z','H','P','C']).
alu86(and, and, ['S','Z','P','C']).
alu86(xor, xor, ['S','Z','P','C']).
alu86(or, or, ['S','Z','P','C']).

% set Z/S/P from operand O while keeping the carry just produced
test_keep_c(A, O, [L1, L2, L3, F1, L4, L5, F2]) :-
    loc(f, A, FA), loc(g, A, GA),
    format(atom(L1), 'jc short ~w', [FA]), format(atom(L2), 'test ~w, 0xff', [O]),
    format(atom(L3), 'jmp short ~w', [GA]), format(atom(F1), '~w:', [FA]),
    format(atom(L4), 'test ~w, 0xff', [O]), L5 = 'stc', format(atom(F2), '~w:', [GA]).

port_out(N, L, ['S','Z','H','P','C']) :-
    N >= 0xA0, N =< 0xBF, !,
    (   N /\ 1 =:= 1 -> L = 'call rt_vdp_ctrl_w' ; L = 'VDP_W' ).
port_out(N, 'call rt_snd_w', ['S','Z','H','P','C']) :- N >= 0xE0, !.
port_out(N, 'call rt_keymode_w', ['S','Z','H','P','C']) :- N >= 0x80, N =< 0x9F, !.
port_out(N, 'call rt_joymode_w', ['S','Z','H','P','C']) :- N >= 0xC0, N =< 0xDF, !.
port_out(_, '; port not decoded on a stock ColecoVision: ignored', []).
port_in(N, L) :-
    N >= 0xA0, N =< 0xBF, !,
    (   N /\ 1 =:= 1 -> L = 'VDP_S' ; L = 'VDP_R' ).
port_in(N, L) :-
    N >= 0xE0, !, ( N /\ 2 =:= 0 -> L = 'call rt_pad1_r' ; L = 'call rt_pad2_r' ).
port_in(_, 'mov al, 0xff').

% ---- generic flag protection -----------------------------------------
% Needed: flags this instruction must produce. Through: flags that must
% survive it unchanged.
wrap(_, Code0, Clob, Prov, Need, Thru, Code) :-
    subtract(Need, ['N'], Need1),
    subtract(Need1, Prov, Missing),
    (   Missing \= [] -> throw(unsupported(flags_not_provided(Missing))) ; true ),
    subtract(Thru, ['N'], Thru1),
    intersection(Clob, Thru1, Bad),
    (   Bad == []
    ->  Code = Code0
    ;   Need1 == []
    ->  (   memberchk('P', Bad)
        ->  append([['SAVEF rt_fsave, rt_fof'], Code0, ['RESTF rt_fsave, rt_fof']], Code)
        ;   uses_ah(Code0)      % runtime routines may use AH: keep the flags in memory
        ->  append([['lahf', 'mov [cs:rt_fsave], ah'], Code0, ['mov ah, [cs:rt_fsave]', 'sahf']], Code)
        ;   append([['lahf'], Code0, ['sahf']], Code)
        )
    ;   ( memberchk('P', Thru1) ; memberchk('P', Need1) )
    ->  % P may live in OF: OF goes along with the bytes LAHF/SAHF move
        mask(Need1, NM), Keep is 0xD5 /\ \(NM), hex(NM, NH), hex(Keep, KH),
        format(atom(M3), 'and ah, ~w', [NH]), format(atom(M7), 'and ah, ~w', [KH]),
        (   memberchk('P', Need1)
        ->  Pre = ['lahf', 'mov [cs:rt_fsave], ah'], OfNew = ['OFSAVE rt_fof']
        ;   Pre = ['SAVEF rt_fsave, rt_fof'], OfNew = []
        ),
        append([Pre, Code0, OfNew,
                ['lahf', M3, 'mov [cs:rt_fnew], ah', 'mov ah, [cs:rt_fsave]', M7,
                 'or ah, [cs:rt_fnew]', 'mov [cs:rt_fsave], ah', 'RESTF rt_fsave, rt_fof']], Code)
    ;   mask(Need1, NM), Keep is 0xD5 /\ \(NM), hex(NM, NH), hex(Keep, KH),
        format(atom(M3), 'and ah, ~w', [NH]),
        format(atom(M7), 'and ah, ~w', [KH]),
        append([['lahf', 'mov [cs:rt_fsave], ah'], Code0,
                ['lahf', M3, 'mov [cs:rt_fnew], ah', 'mov ah, [cs:rt_fsave]', M7,
                 'or ah, [cs:rt_fnew]', 'sahf']], Code)
    ).

uses_ah(Code) :- member(L0, Code), flat(L0, L),
    ( sub_atom(L, _, _, _, 'call ') ; sub_atom(L, _, _, _, 'ah') ; sub_atom(L, _, _, _, 'VDP_C') ), !.
mask16(Fs, M) :- foldl([F, A0, A1]>>(fbit16(F, B), A1 is A0 \/ B), Fs, 0, M).
fbit16('S', 0x80). fbit16('Z', 0x40). fbit16('H', 0x10). fbit16('P', 0x804). fbit16('C', 0x01).
mask(Fs, M) :- foldl([F, A0, A1]>>(fbit(F, B), A1 is A0 \/ B), Fs, 0, M).
fbit('S', 0x80). fbit('Z', 0x40). fbit('H', 0x10). fbit('P', 0x04). fbit('C', 0x01).

% instructions reaching another RAM mirror with no mirror-aware template
check_reader(T) :- cur_mirror(_), T = block(B), \+ memberchk(B, [ldir, ldi, lddr, ldd, outi, ini, cpi, cpd]), !,
    throw(unsupported(mirror_block(B))).
check_reader(_).

% po/pe read PF after logic ops and OF after arithmetic
cond_at(A, pe, J, I) :- !, pv(A, Kind),
    ( Kind == par -> J = jpe, I = jpo ; J = jo, I = jno ).
cond_at(A, po, J, I) :- !, pv(A, Kind),
    ( Kind == par -> J = jpo, I = jpe ; J = jno, I = jo ).
cond_at(_, C, J, I) :- cond(C, J, I).
pv(A, K) :- p_kind(A, [K]), member(K, [par, ovf]), !.
pv(_, _) :- throw(unsupported(parity_or_overflow_unknown)).

% ---- driver -------------------------------------------------------------
translate_one(A, Lines) :-
    insn(A, _, T),
    ( needed(A, Need) -> true ; Need = [] ),
    ( through(A, Thru) -> true ; Thru = [] ),
    retractall(cur_thru(_)), assertz(cur_thru(Thru)),
    retractall(cur_mirror(_)), ( ( mirror_pc(A) ; guard_pc(A) ) -> assertz(cur_mirror(A)) ; true ),
    catch(( check_reader(T),
            (   tr(A, T, Need, C00, Clob, Prov0) -> true
            ;   throw(unsupported(no_template(T)))
            ),
            h_fix(T, Need, Prov0, C00, C0, Prov),
            wrap(A, C0, Clob, Prov, Need, Thru, C1),
            maplist(flat, C1, Body0),
            link_all(A, Body0, Body)
          ),
          unsupported(Why),
          ( assertz(err(A, Why)), format(atom(E), '; UNSUPPORTED ~q', [Why]),
            Body = [E, 'int3'] )),
    lbl(A, L), format(atom(Head), '~w:', [L]),
    format(atom(Cmt), '; ~q', [T]),
    (   poll(A), wait_loop(A)
    ->  % a waiting loop: the runtime takes the interrupt, or uses the wait
        % (it keeps carry, zero and sign, as the check of live flags does)
        loc(p, A, PL), hex(A, AH),
        format(atom(W1), 'mov si, ~w', [AH]), format(atom(W2), 'mov bp, ~w', [PL]),
        format(atom(W4), '~w:', [PL]),
        Poll = [W1, W2, 'jmp rt_wait_poll', W4]
    ;   poll(A), poll_live(A)
    ->  % flags live here (carry, zero, sign): the check keeps them
        loc(p, A, PL), hex(A, AH), loc(q, A, QL),
        format(atom(P2), 'je short ~w', [PL]), format(atom(P3), 'mov si, ~w', [AH]),
        format(atom(P5), '~w:', [PL]), format(atom(Q2), 'jmp short ~w', [QL]),
        format(atom(Q5), '~w:', [QL]),
        Poll = ['mov [cs:rt_pax], ax', 'lahf', 'cmp byte [rt_nmi_pending], 0', P2,
                'sahf', 'mov ax, [cs:rt_pax]', P3, 'jmp rt_take_nmi',
                P5, 'sahf', 'mov ax, [cs:rt_pax]', Q5]
    ;   poll(A)
    ->  loc(p, A, PL), hex(A, AH),
        format(atom(P2), 'je short ~w', [PL]), format(atom(P3), 'mov si, ~w', [AH]),
        format(atom(P5), '~w:', [PL]),
        Poll = ['cmp byte [rt_nmi_pending], 0', P2, P3, 'jmp rt_take_nmi', P5]
    ;   Poll = []
    ),
    append([[Head, Cmt], Poll, Body], Lines).

flat(X, X) :- atom(X), !.
flat(A + B, X) :- flat(A, XA), flat(B, XB), atom_concat(XA, XB, X).

emit(Line) :-
    (   sub_atom(Line, _, 1, 0, ':'), \+ sub_atom(Line, 0, 1, _, ';')
    ->  format('~w~n', [Line])
    ;   format('    ~w~n', [Line])
    ).

main :-
    current_prolog_flag(argv, [In]),
    consult(In),
    file_directory_name(In, Dir0), directory_file_path(Dir0, 'near.pl', NearF),
    ( exists_file(NearF) -> consult(NearF) ; true ),
    directory_file_path(Dir0, 'hand.pl', HandF),
    ( exists_file(HandF) -> consult(HandF) ; true ),
    entry(E), lbl(E, EL),
    format('; generated by ColecoXT translate.pl - do not edit~n'),
    format('cpu 8086~nbits 16~n~n'),
    format('z80_entry equ ~w~n', [EL]),
    nmi_entry(NE0), lbl(NE0, NL), format('z80_nmi equ ~w~n', [NL]),
    ( ram_base(RB) -> true ; RB = 0x7000, assertz(ram_base(RB)) ), hex(RB, RBH),
    format('z80_ram_base equ ~w~n', [RBH]),
    scratch(Scr), hex(Scr, ScrH), format('z80_scratch equ ~w~n~n', [ScrH]),
    format('section .text~n'),
    findall(A, insn(A, _, _), As0), sort(As0, As),
    emit_all(As),
    ( hand(_) -> format('%include "hand.asm"~n') ; true ),
    % Z80 address -> 8086 label pairs for the address table: a file of its
    % own (tools/mktable.py turns it into the 64 KB table image the loader
    % puts in ES), so the code segment holds code only
    file_directory_name(In, Dir), directory_file_path(Dir, 'game.tbl', TF),
    setup_call_cleanup(open(TF, write, TS),
        forall(tentry(T), ( ( ( tconflict(T, _) ; tconflict(_, T) )
                              -> conflict_lbl(T, TL) ; tlbl(T, TL) ),
                            format(TS, '~d ~w~n', [T, TL]) )),
        close(TS)),
    % X and X+8000h share a table slot: pick by the top bit of SI, flags kept
    forall(tconflict(Lo, Hi),
           ( conflict_lbl(Lo, CL), tlbl(Lo, LL), tlbl(Hi, HL), loc(tch, Lo, CH),
             % no flag may change: CX - X is 0 for X and 8000h for X+8000h
             hex(Lo, LoH),
             format('~w:~n    mov [cs:rt_cxs], cx~n    lea cx, [si-~w]~n    jcxz ~w~n    mov cx, [cs:rt_cxs]~n    jmp ~w~n~w:~n    mov cx, [cs:rt_cxs]~n    jmp ~w~n',
                    [CL, LoH, CH, HL, CH, LL]) )),
    % entries into the interpreter: SI = the Z80 address, flags untouched
    forall(interp_stub(T), ( istub(T, IL), hex(T, IH),
                             format('~w:~n    mov si, ~w~n    jmp rt_interp~n', [IL, IH]) )),
    aggregate_all(count, (err(X, _), executed(X)), NE),
    aggregate_all(count, (err(X, _), \+ executed(X)), NU),
    format(user_error, 'unsupported instructions: ~w executed in the reference run, ~w never executed~n', [NE, NU]),
    forall(err(A2, W), ( hex(A2, H2), ( executed(A2) -> T2 = '' ; T2 = ' (never executed)' ),
                         format(user_error, '  ~w ~q~w~n', [H2, W, T2]) )),
    halt(0).

:- initialization((current_prolog_flag(argv, [_|_]) -> main ; true), main).

conflict_lbl(T, L) :- ( tconflict(T, _) -> X = T ; tconflict(X, T) ), loc(tc, X, L).
tlbl(T, L) :- insn(T, _, _), !, lbl(T, L).
tlbl(T, L) :- istub(T, L).

% Instructions are emitted in address order. When code jumps into the
% middle of another instruction, the two overlap: the longer one must
% then jump to its real successor instead of falling into the other.
emit_all([]).
emit_all([A | Rest]) :-
    translate_one(A, Ls), maplist(emit, Ls),
    insn(A, Sz, _), Nx is A + Sz,
    (   Rest = [B | _], B \== Nx, insn(Nx, _, _)
    ->  lbl(Nx, NL), format(atom(J), 'jmp ~w', [NL]), emit(J)
    ;   dropped(Nx)                 % the next instruction is left to the interpreter
    ->  istub(Nx, NL), format(atom(J), 'jmp ~w', [NL]), emit(J)
    ;   true
    ),
    emit_all(Rest).

% LDI/LDD: when P/V (BC not zero) is read later, compute it into OF
ldx(A, Op, Need, Code, Clob, Prov) :-
    tr(A, block(Op), Need, C0, _, _),
    (   memberchk('P', Need)
    ->  append(C0, ['call rt_set_of_bc'], Code), Clob = ['P'], Prov = ['P']
    ;   Code = C0, Clob = [], Prov = []
    ).

% Many Z80 instructions set H to a constant that the 8086 does not put
% in AF. When H is read later, set AF explicitly (other flags kept).
h_fix(T, Need, Prov0, C0, C, Prov) :-
    memberchk('H', Need), \+ memberchk('H', Prov0), h_const(T, V), !,
    ( V =:= 1 -> F = 'or ah, 0x10' ; F = 'and ah, 0xef' ),
    append(C0, ['lahf', F, 'sahf'], C), Prov = ['H' | Prov0].
h_fix(_, _, P, C, C, P).
h_const(cb(_, _), 0).  h_const(bit(_, _), 1).  h_const(rot(_), 0).
h_const(scf, 0).       h_const(ld_a_i, 0).     h_const(ld_a_r, 0).
h_const(in_c(_), 0).   h_const(rld, 0).        h_const(rrd, 0).
h_const(block(B), 0) :- memberchk(B, [ldi, ldd, ldir, lddr]).
