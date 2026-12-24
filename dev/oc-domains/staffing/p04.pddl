;; generate.py staffing --seed 4008 --tasks 6 --skills 3 --max_req 2 --prereq 0.2 --cap 3
(define (problem staffing-p04)
  (:domain staffing)
  (:objects
    t1 t2 t3 t4 t5 t6 - task
    sk1 sk2 sk3 - skill
    k0 k1 k2 k3 - count
  )
  (:init
    (= (total-cost) 0)
    (PRED k1 k0)
    (PRED k2 k1)
    (PRED k3 k2)
    (SPECIALIST-CAPACITY k3)
    (GENERALIST-CAPACITY k2)
    (REQUIRES t1 sk3)
    (REQUIRES t2 sk2)
    (REQUIRES t2 sk1)
    (REQUIRES t3 sk3)
    (REQUIRES t4 sk2)
    (REQUIRES t4 sk3)
    (REQUIRES t5 sk1)
    (REQUIRES t5 sk3)
    (REQUIRES t6 sk2)
    (PREREQ t2 t5)
    (PREREQ t3 t4)
    (PREREQ t3 t6)
    (PREREQ t5 t6)
  )
  (:goal (forall (?t - task) (done ?t)))
  (:metric minimize (total-cost))
)
