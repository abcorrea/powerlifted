;; Optimal: four times extend, then finish: 5. The exact relaxation needs
;; terms of depth 4 (h^max = 5); generic constants close the chain early.
(define (problem chase-cyclic-01)
  (:domain chase-cyclic)
  (:objects n0 n1)
  (:init (START n0) (next n0 n1))
  (:goal (done)))
