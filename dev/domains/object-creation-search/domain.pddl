;; Small delivery domain with object creation: trucks are bought at the
;; headquarters (cost 2) and carry one package at a time. Used to test the
;; creation-aware search engines and the redundant-creation pruning.
(define (domain delivery-creation)
  (:requirements :strips :typing :action-costs)
  (:types
    entity location - object
    package truck - entity)
  (:predicates
    (at ?e - entity ?l - location)
    (in ?p - package ?t - truck)
    (has-space ?t - truck)
    (connected ?l1 - location ?l2 - location)
    (headquarters ?l - location))
  (:functions (total-cost))

  (:action buy-truck
    :parameters (?l - location)
    :precondition (headquarters ?l)
    :effect (and
      (:new (?t - truck)
        (and (at ?t ?l) (has-space ?t)))
      (increase (total-cost) 2)))

  (:action move
    :parameters (?t - truck ?from - location ?to - location)
    :precondition (and (at ?t ?from) (connected ?from ?to))
    :effect (and (not (at ?t ?from)) (at ?t ?to) (increase (total-cost) 1)))

  (:action pick-up
    :parameters (?t - truck ?p - package ?l - location)
    :precondition (and (at ?t ?l) (at ?p ?l) (has-space ?t))
    :effect (and (not (at ?p ?l)) (not (has-space ?t)) (in ?p ?t)
                 (increase (total-cost) 1)))

  (:action drop
    :parameters (?t - truck ?p - package ?l - location)
    :precondition (and (at ?t ?l) (in ?p ?t))
    :effect (and (not (in ?p ?t)) (at ?p ?l) (has-space ?t)
                 (increase (total-cost) 1))))
