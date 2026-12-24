;; Couriers are hired (created) at depots and carry one parcel at a time.
;; Small test domain for the delete-relaxation heuristics with object
;; creation: the relaxed plan has to hire a courier that does not exist yet.
(define (domain courier-hiring)
  (:requirements :strips :typing :action-costs)
  (:types place parcel courier)
  (:predicates
    (depot ?p - place)
    (road ?a ?b - place)
    (courier-at ?c - courier ?p - place)
    (parcel-at ?x - parcel ?p - place)
    (carries ?c - courier ?x - parcel)
    (free ?c - courier))
  (:functions (total-cost))

  (:action hire
    :parameters (?p - place)
    :precondition (depot ?p)
    :effect (and
      (:new (?c - courier)
        (and (courier-at ?c ?p) (free ?c)))
      (increase (total-cost) 3)))

  (:action walk
    :parameters (?c - courier ?a ?b - place)
    :precondition (and (courier-at ?c ?a) (road ?a ?b))
    :effect (and (not (courier-at ?c ?a)) (courier-at ?c ?b)
                 (increase (total-cost) 1)))

  (:action take
    :parameters (?c - courier ?x - parcel ?p - place)
    :precondition (and (courier-at ?c ?p) (parcel-at ?x ?p) (free ?c))
    :effect (and (not (parcel-at ?x ?p)) (not (free ?c)) (carries ?c ?x)
                 (increase (total-cost) 1)))

  (:action give
    :parameters (?c - courier ?x - parcel ?p - place)
    :precondition (and (courier-at ?c ?p) (carries ?c ?x))
    :effect (and (not (carries ?c ?x)) (parcel-at ?x ?p) (free ?c)
                 (increase (total-cost) 1))))
