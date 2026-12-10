# Algorithmes F1, F2, F3, F4 et F11

> **État historique — contribution Steve.** Les résultats et limites de ce document décrivent la branche Windows avant intégration. Pour l'état courant de Nimbus (sept parcours intégrés, validation et blocage S10), consulter la [validation finale](../FINAL-VALIDATION.md) et [la démonstration intégrée](../DEMONSTRATION.md). Les tests Windows de cette version fusionnée restent à rejouer.

Chaque algorithme est décrit tel qu'il est codé, avec ses entrées, ses sorties,
ses refus et ses limites. Aucun comportement cible non implémenté n'est présenté
comme acquis.

---

## F1 — Modèle de ressources et persistance (`nimbus-core/f1-resources`)

### 1.1 Modèle polymorphe

`ResourceImpl<Interface>` implémente les accesseurs communs (`id`, `tenantId`,
`projectId`, `kind`, `spec`, `status`, `tags`) et la réconciliation. Les classes
concrètes (`TenantResource`, `ProjectResource`, `HostResource`, `VmResource`,
`NetworkResource`, `SecurityGroupResource`, `PublicAddressResource`,
`VolumeResource`, `DeploymentResource`) n'ajoutent que leur comportement propre.

`ResourceFields` porte l'identifiant, le locataire, le projet optionnel, la
spécification désirée, le statut observé et les étiquettes. Les objets sont des
**vues en mémoire chargées depuis SQLite** : ils ne possèdent jamais la base.

### 1.2 Réconciliation idempotente

```text
applyObserved(fields, observed):
    si observed.observed == fields.status.observed
       et observed.detail == fields.status.detail
       et observed.placedOn == fields.status.placedOn:
        retourner false                      # aucun changement
    ajouter une transition (at=since, from, to, reason=detail)
    remplacer le statut par observed
    retourner true
```

Conséquence : deux ticks identiques ne produisent ni transition ni événement.
L'historique ne grossit que sur un changement réel.

### 1.3 Création idempotente

```text
create(tenant, spec, key):
    valider tenant, nom (≤128), capacité ≥0, taille des tags, affinités
    refuser Tenant/Project/Host (points d'entrée dédiés)
    empreinte = fingerprint(spec)
    si key non vide:
        si (tenant, key) existe:
            si empreinte identique: retourner la ressource existante
            sinon: Conflict "idempotency key reused with a different request"
    générer ResourceId via IIdGenerator
    transaction:
        insérer resources + resource_specs + resource_status
        insérer resource_tags
        insérer idempotency_keys
    commit
```

Le rejeu d'une même requête avec la même clé ne crée donc pas de doublon ; la
réutilisation d'une clé avec une requête différente est un **conflit explicite**.

### 1.4 Isolation locataire

Toute lecture commence par un prédicat `tenant_id = ?` **avant** l'identifiant.
Une ressource d'un autre locataire et une ressource inexistante renvoient le même
`Error::NotFound` : aucune fuite d'existence. La scène 1 le vérifie sur `get`,
`list` et `allocateAddress` (réseau étranger).

### 1.5 Allocation d'adresse

```text
allocateAddress(tenant, network, owner):
    lire le CIDR du réseau filtré par tenant      # étranger => NotFound
    lire le sous-réseau
    reconstruire un Ipam à partir du CIDR
    rejouer les allocations existantes (reserve)
    allouer la plus petite adresse libre
    insérer (subnet_id, address, tenant_id, resource_id)
```

L'allocation est donc déterministe et persistante ; la passerelle, l'adresse
réseau et l'adresse de diffusion ne sont jamais distribuées.

### 1.6 Persistance

`EngineDatabase` ouvre **une connexion par objet**, active WAL, clés étrangères
et un `busy_timeout` borné, applique les migrations dans une transaction et
refuse un checksum modifié. `ResourceStore` utilise exclusivement des requêtes
préparées avec valeurs liées.

---

## F2 — Réseaux privés (`nimbus-core/f2-networks`)

### 2.1 CIDR et adresses

`Cidr::parse` refuse un préfixe hors `0..32` et toute adresse mal formée. Les
conventions de plage utilisable sont explicites et testées :

| Préfixe | Adresses utilisables | Première utilisable | Dernière utilisable |
|---|---|---|---|
| `0..30` | `2^(32-p) - 2` (réseau et diffusion réservés) | `network + 1` | `broadcast - 1` |
| `31` | `2` (lien point-à-point RFC 3021) | `network` | `broadcast` |
| `32` | `1` (hôte unique) | `network` | `network` |

`overlaps` compare les intervalles `[network, broadcast]`. Un chevauchement est
donc détecté même si les préfixes diffèrent (`10.10.0.0/24` et
`10.10.0.128/25`).

### 2.2 IPAM

```text
Ipam(pool):
    si prefixe <= 30:
        low  = network + 2        # la première utilisable est la passerelle
        high = broadcast - 1
    sinon: aucun espace allouable

allocate(owner, reservedUntil):
    refuser si pool épuisé (QuotaExceeded)
    chercher la plus petite adresse libre à partir de hint
    si aucune au-dessus: repartir de low (adresses libérées)
    enregistrer le lease et avancer hint
    retourner { address, owner, reservedUntil, reserved }
```

Propriétés : allocation déterministe, pas de collision, passerelle/réseau/
diffusion jamais distribués, libération et expiration prises en charge. Pour
`/31` et `/32`, l'allocation est refusée par conception.

### 2.3 Groupes de sécurité

Validation à l'insertion :

- protocole ∈ {`tcp`, `udp`, `icmp`} ;
- ports dans `0..65535`, avec `portFrom <= portTo` ;
- pour `icmp`, les deux ports doivent être nuls ;
- CIDR valide.

Évaluation : **refus par défaut**. Une règle autorise si direction, protocole,
CIDR source et port correspondent. Si la règle est `stateful` et que le flux est
entrant, une connexion `(protocole, port, distant)` est mémorisée jusqu'à
`now + timeout`. Une réponse sortante n'est autorisée que si cette connexion
existe et n'a pas expiré. `expireConnections` et `closeConnection` nettoient
l'état.

### 2.4 Appairage de réseaux

```text
NetworkPairing(a, b):
    si a.tenant == b.tenant        => Refused
    si a.cidr chevauche b.cidr     => Refused (reason explicite)
    sinon                          => AwaitingConsent

consent(tenant):
    seul un propriétaire peut consentir (sinon Forbidden)
    deux consentements => Active
withdraw(tenant):
    propriétaire seulement ; désactive immédiatement
```

Un refus est un **état** avec `refusalReason()`, pas une exception : il reste
affichable à la console.

---

## F3 — Ordonnancement (`nimbus-core/f3-scheduler`)

### 3.1 Contraintes durs (`Constraints.cpp`)

Ordre d'évaluation, identique pour toutes les stratégies et la préemption :

1. hôte non nul ;
2. état observé `Running` ;
3. zone demandée (si `preferredZone` non vide) ;
4. capacité CPU ;
5. capacité RAM ;
6. capacité stockage ;
7. anti-affinité : aucune ressource listée ne doit être sur cet hôte ;
8. affinité : toutes les ressources listées doivent être sur cet hôte.

Chaque refus produit un `RejectionCode` et une explication en français. Si le
catalogue est nul, l'affinité et l'anti-affinité sont **documentées comme
ignorées** ; l'état, la zone et la capacité restent vérifiés.

### 3.2 First-fit

Parcourt les hôtes dans l'ordre stable du catalogue et retient le premier
éligible. Complexité `O(nb_hôtes)` ; aucun score, donc résultat dépendant de
l'ordre fourni (mais cet ordre est stable par contrat).

### 3.3 Weighted-score

Pour chaque hôte éligible, on calcule la capacité restante **après** placement :

```text
score = 0.45 * (cpu_libre_apres / cpu_total)
      + 0.35 * (ram_libre_apres / ram_total)
      + 0.20 * (stockage_libre_apres / stockage_total)
```

- Une dimension totale nulle vaut 0 (évite la division par zéro).
- Le score le plus **élevé** gagne : il favorise un hôte encore équilibré et
  limite la fragmentation.
- Deux scores à moins de `1e-9` sont considérés égaux ; l'égalité est tranchée
  par `HostId::toString()` le plus petit. Le résultat est donc stable quel que
  soit l'ordre d'itération.
- Les rejets sont conservés dans `PlacementDecision::rejections` pour
  l'explicabilité.

### 3.4 Quota

Le quota est consulté **avant** la stratégie :

- `Within` : placement normal ;
- `SoftLimit` : placement autorisé, note ajoutée à l'explication ;
- `HardLimit` : refus immédiat, sans évaluation d'hôte ;
- erreur du service de quota : propagation de l'erreur (échec fermé).

### 3.5 Préemption

Conditionnée par `allowPreemption` **et** par l'échec de la stratégie.

```text
pour chaque hôte dont le refus est un manque de capacité:
    free = freeCapacity - overlay
    si la demande tient: rien à préempter
    candidats = ressources de l'hôte, hors victimes déjà évincées
    trier par priorité croissante puis ResourceId
    évincer tant que la capacité manque et que priorité < priorité_demande
    retenir le plan avec le moins de victimes
```

Les hôtes refusés pour état, zone ou affinité sont ignorés : la préemption ne
peut pas corriger ces causes. Une réservation inconnue ou nulle est ignorée
(échec fermé). Le plan retenu libère de la capacité dans l'`overlay` puis
réserve la demande.

### 3.6 Reprise ordonnée

```text
replan(pending, hosts):
    stable_sort(pending): priorité décroissante, puis ResourceId croissant
    overlay = {}
    pour chaque requête:
        outcome = placeWithOverlay(requête, hosts, overlay)
        si placée: overlay réserve la capacité
    retourner les outcomes dans l'ordre de traitement
```

L'`overlay` est une **capacité virtuelle déjà consommée** : deux machines
récupérées ne peuvent pas réserver deux fois la même capacité. Le tri stable
garantit un ordre reproductible.

### 3.7 Métriques d'affichage

`fillRatio` est la moyenne pondérée des taux d'utilisation (mêmes poids
0.45/0.35/0.20), bornée à `[0,1]`. `fragmentation` mesure, par hôte, le
déséquilibre entre dimensions libres : `1 - min(u)/max(u)`, et vaut 0 pour un
hôte plein. Ces valeurs sont **affichage uniquement** ; elles ne servent ni à
l'argent ni à une décision.

---

## F4 — Contrôleurs de déploiement (`nimbus-core/f4-controllers`)

### 4.1 Réconciliation désiré/observé

```text
compareDeployment(desired, replicas):
    slots = réplicas Pending/Creating/Running
    broken = Running non saines
    si desired.state != Running:
        supprimer tous les slots
    sinon:
        remplacer broken
        usable = slots - broken
        missing = max(0, desired.instances - usable)
        surplus = max(0, usable - desired.instances)
        supprimer le surplus: provisioning d'abord, puis createdAt croissant
        créer missing
```

Le plan est **pur et déterministe**. Un déploiement convergé renvoie un plan
vide : le tick suivant ne fait rien.

### 4.2 Autoscaling à hystérésis

```text
observe(load, at):
    refuser load hors [0,100]
    si downThreshold < load < upThreshold: aucune action   # bande morte
    si at - lastChangeAt < cooldown: aucune action          # refroidissement
    si load >= upThreshold: desired = min(desired + upStep, maxReplicas)
    si load <= downThreshold: desired = max(desired - downStep, minReplicas)
    si changement: lastChangeAt = at
```

Le refroidissement est **global** (un seul `lastChangeAt`), pas par direction.
Les bornes `min/max` sont normalisées à la construction : `max < min` devient
`max = min`, et les pas nuls deviennent 1.

### 4.3 Mise à jour progressive et rollback

```text
requestRevision(nouvelle):
    refuser révision vide, identique, rollout déjà actif, déploiement arrêté

stepRollout:
    si un réplica de la nouvelle révision a disparu => rollback
    si un réplica Running de la nouvelle révision est malsain => rollback
    si une vague est en vol:
        attendre que tous les nouveaux soient Running
        si délai de santé dépassé => rollback
        supprimer autant d'anciens que créés dans la vague
        si plus d'anciens => finishRollout
    sinon:
        créer une vague de taille rolloutBatchSize (bornée au nombre d'anciens)
        deadline = now + creationDelayMs + healthTimeoutMs
```

Un rollback supprime tous les réplicas de la révision cible, incrémente
`metrics.rollbacks`, publie `deployment.rollout.failed` puis
`deployment.rollback.completed`, et laisse l'ancienne révision courante
intacte. La scène 4 vérifie ce chemin avec un réplica `v2` rendu malsain.

### 4.4 Phases

`Absent`, `Converged`, `Scaling`, `Recovering`, `RollingOut`, `RollingBack`,
`Stopped`. La phase est recalculée à chaque tick à partir du nombre de réplicas,
des sains, des provisionnés et de l'état désiré. Un snapshot est une **copie par
valeur** (`DeploymentSnapshot`) : il peut traverser la frontière worker/GUI sans
référence à l'état interne.

### 4.5 Idempotence

`reconcile()` commence par avancer les cycles de vie, puis applique un seul
plan. Si rien n'a changé, il renvoie `false`. Les événements ne sont publiés que
sur transition. Deux ticks identiques produisent donc le même état et aucun
nouvel événement.

---

## F11 — Générateur de pannes déterministe (`nimbus-core/f11-chaos`)

### 5.1 Entrées

- `ChaosProfile` : horizon, nombre maximal de pannes d'hôte, de zone, de liens,
  de pics de charge, délais de réparation, latence et perte bornées.
- `ChaosInventory` : hôtes (id, zone), zones, liens (nom, extrémités).
- Une graine `uint64` et un `IDeterministicRng` injecté.

### 5.2 Validation du profil

Le profil est refusé si : horizon ≤ 0 ; délai minimal ≤ 0 ; délai maximal <
minimal ou > horizon ; latence minimale < 1 ; latence maximale < minimale ;
perte minimale > 100 ; perte maximale < minimale ou > 100.

### 5.3 Génération

```text
construire root = rng.fork("f11.chaos")
valider l'inventaire (ids vides ou dupliqués => InvalidArgument)
pour chaque catégorie:
    fork d'un flux nommé ("hosts", "zones", "links", "load")
    tirer un ordre mélangé déterministe des sujets
    pour chaque sujet retenu:
        tirer un début dans [0, horizon - délai]
        créer l'événement de panne
        créer l'événement de récupération à début + délai
trier les événements par (at, sequence)
```

Propriétés garanties par le code et les tests :

- même graine + même inventaire + même profil ⇒ **même calendrier** ;
- chaque panne d'hôte ou de zone est suivie d'une récupération ;
- un pic de charge est suivi d'un retour à la normale ;
- les événements restent dans `[0, horizon]` ;
- latence et perte restent dans les bornes du profil ;
- `generate()` est `const` et n'avance pas le RNG injecté : deux générateurs de
  même graine produisent le même résultat quel que soit l'ordre des appels ;
- les détails sont du JSON compact construit à la main, sans secret.

`ChaosSchedule` matérialise les intervalles de panne et répond à
`isHostDownAt(host, at)` / `isZoneDownAt(zone, at)` sans rebalayer tous les
événements.

### 5.4 Application

Le générateur **décrit** les pannes ; il ne les applique pas. C'est la scène 3
qui consomme le calendrier, appelle `SimulatedFleet::failHost`/`failZone`, puis
`Scheduler::replan`. Cette séparation est volontaire : le moteur décide, le
simulateur possède le monde observé.
