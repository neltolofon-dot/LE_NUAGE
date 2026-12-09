# F3 — Ordonnanceur

Propriétaire : EDJROSSE Steve. Stratégies interchangeables dérivant de
`contracts::IPlacementStrategy`, explications de placement/refus, réordonnancement,
préemption, taux de remplissage et fragmentation.

- `Constraints.*` : règles d'éligibilité partagées (état observé, zone, CPU/RAM/stockage,
  affinité, anti-affinité) et motif de refus français par hôte.
- `FirstFitStrategy` et `WeightedScoreStrategy` : les deux stratégies, sélectionnées par
  `IPlacementStrategy`, sans état modifié.
- `Scheduler` : barrière de quota (`contracts::IBillingEngine::checkQuota`), préemption
  limitée aux victimes de priorité strictement inférieure et activée par
  `PlacementRequest::allowPreemption`, replacement après panne par priorité décroissante.
- `PlatformMetrics` : taux de remplissage pondéré et fragmentation (doubles d'affichage).

Tout est simulé et local : aucun hôte, réseau ou horloge réels.
