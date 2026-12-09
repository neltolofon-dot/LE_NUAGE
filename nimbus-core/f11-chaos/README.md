# F11 — Pannes et chaos

Générateur déterministe de calendrier de pannes, sans horloge système, sans
réseau et sans entropie non reproductible. Une même graine, un même inventaire
et un même profil produisent exactement les mêmes événements.

## Événements

| Type | Sujet | Charge utile |
|---|---|---|
| `host.failed` | identifiant d'hôte | hôte, zone, délai de réparation |
| `host.recovered` | identifiant d'hôte | hôte, zone, durée d'indisponibilité |
| `zone.failed` | nom de zone | zone, délai de réparation |
| `zone.recovered` | nom de zone | zone, durée d'indisponibilité |
| `link.latency` | nom de liaison | extrémités, latence bornée |
| `link.loss` | nom de liaison | extrémités, perte bornée en pourcentage |
| `load.spike` | identifiant d'hôte | hôte, zone, charge 70–99 % |
| `load.normal` | identifiant d'hôte | hôte, zone, charge normale (25 %) |

Chaque panne d'hôte ou de zone est suivie de sa réparation dans l'horizon. Les
événements sont triés par `(at, sequence)`, la séquence est strictement
croissante et unique, et aucun événement ne sort de `[0, horizon]`.

## API

- `ChaosInventory` : hôtes avec zone, zones, liaisons. Les doublons sont
  refusés (`InvalidArgument`).
- `ChaosProfile` : horizon, nombre de pannes par famille, délais de réparation,
  bornes de latence et de perte. `isValid()` et `validationError()` exposent les
  bornes documentées.
- `ChaosGenerator` : construit un `ChaosSchedule`. L'aléa injecté ne sert qu'à
  dériver des flux nommés (`hosts`, `zones`, `links`, `load`) au moment de la
  construction ; `generate()` est pur et ne consomme pas le générateur injecté.
- `ChaosSchedule` : événements, `failuresOf(hôte)`, `isHostDownAt`,
  `isZoneDownAt`, graine et libellé de flux. Les requêtes temporelles évitent aux
  contrôleurs de parcourir tout le calendrier.

Le générateur **décrit** les pannes ; il ne les applique pas. L'application au
monde simulé (état observé des hôtes, zones, liaisons, charge) est faite par
`hotes` (`SimulatedFleet` et le pilote de la scène 3). Les contrôleurs F3/F4
décident ensuite des replacements.

## Tests

`tests/test_chaos_generator.cpp` (14 tests) couvre : rejeu octet pour octet,
divergence entre graines, ordre/séquence, panne toujours réparée, bornes de
latence et de perte, variabilité des charges (pic 70–99 %, retour à 25 %),
inventaire vide, doublons, profil invalide, requêtes temporelles et JSON sans
secret.

## Limites

- Une dégradation de liaison est un état observé (latence/perte) ; le simulateur
  ne modélise pas les paquets, les retransmissions ou un temps de bout en bout.
- Les scènes d'application vivent dans `hotes`, pas dans cette bibliothèque :
  F11 fournit le calendrier, F3/F4 et `hotes` fournissent la réaction.
