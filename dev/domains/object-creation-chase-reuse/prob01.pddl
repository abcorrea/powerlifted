;; An empty truck stands at the headquarters: buying is redundant.
;; Optimal: load, drive, unload = 3.
(define (problem chase-reuse-01)
  (:domain chase-reuse)
  (:objects hq l1 - loc t0 - truck p - pkg)
  (:init
    (HQ hq) (ROAD hq l1) (ROAD l1 hq)
    (at t0 hq) (has-space t0) (pkg-at p hq)
    (= (total-cost) 0))
  (:goal (pkg-at p l1))
  (:metric minimize (total-cost)))
