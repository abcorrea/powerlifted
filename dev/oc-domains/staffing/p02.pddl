;; generate.py staffing --seed 2008 --tasks 4 --skills 2 --max_req 2 --prereq 0.3 --cap 2
(define (problem staffing-p02)
  (:domain staffing)
  (:objects
    t1 t2 t3 t4 - task
    sk1 sk2 - skill
    k0 k1 k2 - count
  )
  (:init
    (= (total-cost) 0)
    (PRED k1 k0)
    (PRED k2 k1)
    (SPECIALIST-CAPACITY k2)
    (GENERALIST-CAPACITY k2)
    (REQUIRES t1 sk2)
    (REQUIRES t2 sk1)
    (REQUIRES t3 sk2)
    (REQUIRES t3 sk1)
    (REQUIRES t4 sk2)
    (PREREQ t1 t4)
  )
  (:goal (forall (?t - task) (done ?t)))
  (:metric minimize (total-cost))
)
