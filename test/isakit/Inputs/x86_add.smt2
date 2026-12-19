; ADD r64, r64 with REX.W and the trap flag clear retires, writes the sum to
; the register of ModRM.rm, sets ZF and CF from the sum, advances RIP by 3,
; and writes no other register.
(define-fun dst () (_ BitVec 5) (concat #b0 ((_ extract 0 0) enc0) ((_ extract 18 16) enc0)))
(define-fun src () (_ BitVec 5) (concat #b0 ((_ extract 2 2) enc0) ((_ extract 21 19) enc0)))
(define-fun sum () (_ BitVec 64) (bvadd (select s0.GPR dst) (select s0.GPR src)))
(declare-const i (_ BitVec 5))
(assert (= ((_ extract 3 3) enc0) #b1))
(assert (= ((_ extract 8 8) s0.RFLAGS) #b0))
(assert (= s0.Repeat_String_Operation #b0))
(assert (= s0.MSRLIST__In_Process #b0))
(assert (not (and (= outcome1 Outcome.Retired)
                  (= (select s1.GPR dst) sum)
                  (= ((_ extract 6 6) s1.RFLAGS) (ite (= sum #x0000000000000000) #b1 #b0))
                  (= ((_ extract 0 0) s1.RFLAGS) (ite (bvult sum (select s0.GPR dst)) #b1 #b0))
                  (= s1.RIP (bvadd s0.RIP #x0000000000000003))
                  (or (= i dst) (= (select s1.GPR i) (select s0.GPR i))))))
(check-sat)
