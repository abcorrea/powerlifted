;; Relay network with object creation and recursive axioms.
;;
;; Fragment: derived predicates (positive recursion: transitive closure)
;; that must be derived THROUGH created objects, plus negated
;; preconditions and inequality.
;;
;; Terminals stand at sites of a map. Relays can be built (created) at
;; buildable sites; two nodes at adjacent sites can be linked if both have
;; a free port. The goal asks that pairs of terminals are connected, which
;; is the transitive closure of the links. Relays are expensive, links are
;; cheap: good plans are small Steiner forests.

(define (domain relay-network)
  (:requirements :strips :typing :equality :negative-preconditions
                 :derived-predicates :action-costs)
  (:types site node count - object)
  (:predicates
    (ADJACENT ?s1 ?s2 - site)      ; symmetric
    (BUILDABLE ?s - site)
    (RELAY-PORTS ?k - count)
    (PRED ?k ?j - count)           ; ?j = ?k - 1
    (at ?n - node ?s - site)
    (free-ports ?n - node ?k - count)
    (link ?n1 ?n2 - node)          ; symmetric
    (connected ?n1 ?n2 - node))
  (:functions (total-cost))

  (:derived (connected ?a ?b - node)
    (link ?a ?b))
  (:derived (connected ?a ?b - node)
    (exists (?c - node) (and (link ?a ?c) (connected ?c ?b))))

  (:action build-relay
    :parameters (?s - site ?k - count)
    :precondition (and (BUILDABLE ?s) (RELAY-PORTS ?k))
    :effect (and
      (:new (?n - node) (and (at ?n ?s) (free-ports ?n ?k)))
      (increase (total-cost) 5)))

  (:action connect
    :parameters (?n1 ?n2 - node ?s1 ?s2 - site ?k1 ?j1 ?k2 ?j2 - count)
    :precondition (and
      (not (= ?n1 ?n2))
      (at ?n1 ?s1) (at ?n2 ?s2) (ADJACENT ?s1 ?s2)
      (not (link ?n1 ?n2))
      (free-ports ?n1 ?k1) (PRED ?k1 ?j1)
      (free-ports ?n2 ?k2) (PRED ?k2 ?j2))
    :effect (and
      (link ?n1 ?n2) (link ?n2 ?n1)
      (not (free-ports ?n1 ?k1)) (free-ports ?n1 ?j1)
      (not (free-ports ?n2 ?k2)) (free-ports ?n2 ?j2)
      (increase (total-cost) 1)))
)
