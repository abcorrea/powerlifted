;; Chase view of the delete relaxation (dev/oc-chase-notes.md), test 3:
;; a settlers fragment that is jointly acyclic but not weakly acyclic.
;; The place ?p of build-train and the new vehicle both occur in the first
;; position of 'holds' (both are stores), which is a special self-loop in
;; the position graph. Joint acyclicity holds because ?p also occurs in
;; type@place, which no created object can reach. The frontier of the
;; created train is {?p}; the level ?n is irrelevant for it.
(define (domain chase-ja)
  (:requirements :strips :typing)
  (:types place vehicle - store resource level)
  (:constants iron wood nothing - resource)
  (:predicates
    (CONNECTED ?a ?b - place)
    (LEVEL ?n - level)
    (is-at ?v - vehicle ?p - place)
    (holds ?s - store ?r - resource))

  (:action build-train
    :parameters (?p - place ?n - level)
    :precondition (and (holds ?p iron) (LEVEL ?n))
    :effect (and
      (not (holds ?p iron))
      (:new (?v - vehicle) (and (is-at ?v ?p) (holds ?v nothing)))))

  (:action move-train
    :parameters (?v - vehicle ?a ?b - place)
    :precondition (and (is-at ?v ?a) (CONNECTED ?a ?b))
    :effect (and (not (is-at ?v ?a)) (is-at ?v ?b)))

  (:action load
    :parameters (?v - vehicle ?p - place ?r - resource)
    :precondition (and (is-at ?v ?p) (holds ?p ?r) (holds ?v nothing))
    :effect (and (not (holds ?p ?r)) (not (holds ?v nothing)) (holds ?v ?r)))

  (:action unload
    :parameters (?v - vehicle ?p - place ?r - resource)
    :precondition (and (is-at ?v ?p) (holds ?v ?r))
    :effect (and (not (holds ?v ?r)) (holds ?p ?r) (holds ?v nothing))))
