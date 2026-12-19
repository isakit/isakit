; PUSH r64 with the trap flag clear decrements RSP by 8 and writes the
; register, as it was before the push, at the new RSP, when the 8 bytes that
; it writes are canonical.
(define-fun r () (_ BitVec 5) (concat #b00 ((_ extract 2 0) enc0)))
(define-fun rsp () (_ BitVec 64) (bvsub (select s0.GPR #b00100) #x0000000000000008))
(define-fun last () (_ BitVec 64) (bvadd rsp #x0000000000000007))
(assert (= rsp ((_ sign_extend 16) ((_ extract 47 0) rsp))))
(assert (= last ((_ sign_extend 16) ((_ extract 47 0) last))))
(assert (= ((_ extract 8 8) s0.RFLAGS) #b0))
(assert (= s0.Repeat_String_Operation #b0))
(assert (= s0.MSRLIST__In_Process #b0))
(assert (not (and (= outcome1 Outcome.Retired)
                  (= (select s1.GPR #b00100) rsp)
                  (= e1 (cut.X86__Write_Memory_64.env e0 rsp #x40 (select s0.GPR r))))))
(check-sat)
