;; Optimal: make i1 (2), pack i1, split (1), pack i2, pack i3, and
;; make + pack for i4 and i5 (3 each): 2 + 1 + 1 + 1 + 1 + 3 + 3 = 12.
;; h^max of the initial state: packed(i2) = make + split + pack = 4.
;; Terms: 3 ready items x 3 stamps = 9 over all parameters; with frontier
;; terms 3 for make plus one per piece of split = 5.
(define (problem chase-frontier-01)
  (:domain chase-frontier)
  (:objects i1 i2 i3 i4 i5 - item s1 s2 s3 - stamp)
  (:init
    (ready i1) (ready i4) (ready i5)
    (STAMP s1) (STAMP s2) (STAMP s3)
    (PARTS i1 i2 i3)
    (= (total-cost) 0))
  (:goal (and (packed i1) (packed i2) (packed i3) (packed i4) (packed i5)))
  (:metric minimize (total-cost)))
