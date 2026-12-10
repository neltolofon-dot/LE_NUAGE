# Diagrammes de séquence

> **État historique — contribution Steve.** Les résultats et limites de ce document décrivent la branche Windows avant intégration. Pour l'état courant de Nimbus (sept parcours intégrés, validation et blocage S10), consulter la [validation finale](../FINAL-VALIDATION.md) et [la démonstration intégrée](../DEMONSTRATION.md). Les tests Windows de cette version fusionnée restent à rejouer.

Trois flux sont détaillés : le **placement** d'une ressource, la **réconciliation**
d'un déploiement, et la **réparation après panne** avec priorité. Les diagrammes
reflètent le code des scènes 2 à 4 (`hotes/src/Scenes.cpp`) et des composants
`f3`/`f4`/`f11`.

## 1. Placement d'une ressource (F3)

```mermaid
sequenceDiagram
    autonumber
    participant C as Scène ou appelant
    participant S as Scheduler
    participant Q as IBillingEngine
    participant T as IPlacementStrategy
    participant K as Constraints (evaluateHost)
    participant L as IHostCatalog
    participant F as SimulatedFleet

    C->>S: place(request, hosts)
    S->>S: refuser si required.isNegative()
    S->>Q: checkQuota(tenant, required)
    Q-->>S: Within / SoftLimit / HardLimit

    alt HardLimit
        S-->>C: placed=false, explanation "quota du locataire dépassé"
    else Quota accepté (note si SoftLimit)
        S->>T: decide(request, vues d'hôtes)
        loop chaque hôte
            T->>K: evaluateHost(host, request, catalog)
            K-->>T: Eligibility(code, reason)
            alt inéligible
                T->>T: rejet motivé (état, zone, cpu, ram, stockage, affinité)
            else éligible
                T->>T: score pondéré ou premier éligible
            end
        end
        T-->>S: PlacementDecision + rejets ordonnés

        alt un hôte est retenu
            S->>S: addOverlay(host, required)
            S-->>C: placed=true, host, explication
        else aucun hôte et allowPreemption
            S->>L: resourcesOn(host), priorityOf, capacityOf
            S->>S: planPreemption : victimes de priorité strictement inférieure
            S-->>C: placed=true + victimes, ou refus expliqué
        else aucun hôte sans préemption
            S-->>C: placed=false + liste des rejets
        end
    end

    C->>F: place(SimulatedPlacement)
    F->>F: vérifier hôte connu, non tombé, capacité suffisante
    F-->>C: Result<void> (capacité réservée, aucune surallocation)
```

Points vérifiés :

- Le **quota passe avant** toute évaluation d'hôte. Un `HardLimit` renvoie une
  décision non placée sans consulter la stratégie. Un `SoftLimit` place mais
  ajoute une note à l'explication.
- La préemption n'est tentée que si `PlacementRequest::allowPreemption` est vrai
  et si la stratégie n'a trouvé aucun hôte. Les victimes sont triées par
  priorité croissante puis par identifiant, et seules celles de priorité
  **strictement inférieure** à la demande peuvent être évincées.
- Le plan de préemption retenu est celui qui évince **le moins de victimes**.
- Un `overlay` de capacité simule les réservations déjà faites pendant la passe
  de reprise : deux machines récupérées ne peuvent pas réserver deux fois la même
  capacité.
- `SimulatedFleet::place` refuse un hôte inconnu ou tombé, une ressource déjà
  placée, ou une capacité insuffisante. La surallocation n'est donc pas
  seulement une convention : elle est rejetée.

## 2. Réconciliation d'un déploiement (F4)

```mermaid
sequenceDiagram
    autonumber
    participant H as Horloge simulée
    participant D as DeploymentController
    participant R as Reconciler
    participant A as Autoscaler
    participant E as IEventSink

    loop un tick de contrôle
        D->>H: now()
        D->>D: advanceLifecycle(now)
        Note right of D: Creating -> Running si readyAt atteint

        D->>R: compareDeployment(desired, replicas)
        R->>R: Pending/Creating occupent un slot
        R->>R: saines = Running et healthy
        R-->>D: Drift(toCreate, toDelete, toReplace, explanation)

        alt drift.converged()
            D->>D: aucune action
        else écart
            D->>D: supprimer les réplicas à remplacer
            D->>D: supprimer le surplus (provisioning d'abord, puis plus ancien)
            D->>D: créer le nombre manquant
            D->>E: événements de transition
        end

        D->>D: computePhase()
        D->>D: rafraîchir métriques et snapshot
    end

    opt échantillon de charge
        D->>A: observe(loadPercent, now)
        A-->>D: ScaleDecision (changed, cooling, explanation)
        D->>D: ajuster desiredInstances si autorisé
    end
```

Points vérifiés :

- `compareDeployment` est **pur** : même entrée, même plan. Un déploiement
  convergé renvoie un `Drift` vide, donc un tick supplémentaire ne fait rien.
- `Pending` et `Creating` occupent déjà un slot désiré : la réconciliation ne
  crée pas de doublons pendant qu'une instance démarre.
- Le surplus supprime d'abord les réplicas encore en création, puis les plus
  anciens, afin de ne pas démonter inutilement un ensemble sain.
- L'autoscaler utilise une **bande morte** (`downThreshold < charge <
  upThreshold` : aucune action) et un **refroidissement global** après chaque
  changement. Un échantillon répété dans la bande ou pendant le refroidissement
  est sans effet.
- `reconcile()` renvoie `true` seulement si quelque chose a changé (transition,
  création, suppression, vague ou rollback).

## 3. Réparation après panne (F11 + F3 + flotte simulée)

```mermaid
sequenceDiagram
    autonumber
    participant G as ChaosGenerator
    participant C as Scène
    participant F as SimulatedFleet
    participant S as Scheduler
    participant E as TranscriptSink

    G-->>C: ChaosSchedule trié par (at, sequence)
    C->>C: sélectionner les événements jusqu'à la dernière panne

    C->>F: failHost(host) ou failZone(zone)
    F-->>C: placementsOnDownHosts()
    loop chaque placement perdu
        C->>F: unplace(resource)
        C->>C: ajouter resource à pending
    end
    C->>E: deployment.degraded {lost, pending}

    C->>S: replan(pending, hosts)
    S->>S: stable_sort priorité décroissante, puis ResourceId
    loop chaque requête
        S->>S: placeWithOverlay(request, hosts, overlay)
        S-->>C: ReplacementOutcome(placed, host, explanation)
        alt placé
            C->>F: place(placement)
            C->>E: repair.placed
        else refusé
            C->>C: conserver dans pending
            C->>E: repair.refused
        end
    end

    Note over C,S: aucune machine n'est placée sur un hôte ou une zone morte

    G-->>C: host.recovered / zone.recovered
    C->>F: recoverHost / recoverZone
    C->>S: replan(pending)
    S-->>C: placements restants
    C->>E: deployment.repaired
```

Points vérifiés :

- L'ordre de reprise est **priorité décroissante**, égalité tranchée par
  `ResourceId::toString()`. La scène 3 vérifie explicitement que les services
  critiques (priorité 10) passent avant les traitements de fond (priorité 1).
- L'état désiré reste à 8 machines pendant la panne : `placé + en attente = 8`.
  La dégradation est donc visible sans être confondue avec une suppression.
- Une zone morte est exclue par `SimulatedHost::down()` et
  `isZoneDown(zone)` ; le test vérifie qu'aucun placement ne subsiste dessus.
- Les événements `link.latency`, `link.loss`, `load.spike` et `load.normal` sont
  appliqués au monde simulé, avec des valeurs bornées par le profil F11.
- À la fin, les hôtes reviennent, `pending` se vide et les 8 machines sont
  replacées.
