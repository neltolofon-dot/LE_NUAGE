# Mesure, quotas et facturation — F10

Implémentation : `nimbus-core/include/nimbus/core/billing/Metering.hpp`,
`src/billing/Metering.cpp`, `database/schema/billing_001.sql`, tests
`core.billing`. Les contrats `Billing.hpp` restent inchangés.

## Règles arithmétiques

Tous les montants et compteurs sont des entiers signés de 64 bits. Aucun
`double`, aucune unité monétaire flottante, aucune conversion via virgule
flottante. Chaque ligne est calculée en multipliant une quantité entière par un
prix unitaire entier ; les débordements d'agrégation, produit, sous-total,
taxe et total sont refusés explicitement (`QuotaExceeded`), sans saturation
silencieuse. Les quotas persistés mal typés ou négatifs sont refusés.

Les quantités facturables sont obtenues par divisions entières :
`cpuSeconds / 60`, `storageMiBSeconds / 3600`, `trafficMiB / 10`. Les restes
inférieurs à une unité ne sont pas facturés (arrondi vers le bas documenté).
Les paliers sont :

| Ressource | Palier 1 | Palier 2 |
|---|---|---|
| CPU | 60 unités à 5 | au-delà à 8 |
| Stockage | 1 unité à 2 | au-delà à 3 |
| Trafic | 10 unités à 1 | au-delà à 2 |

La taxe vaut `sousTotal * 20 / 100`, avec troncature entière. Le total est la
somme exacte des lignes et de la taxe. Le condensat SHA-256 de vérification
couvre locataire, période, lignes, sous-total, taxe et total.

## Recalcul indépendant

`independentRecompute` n'appelle pas `invoice`. Depuis les événements bruts,
il applique le tarif supérieur puis soustrait la remise du premier palier ;
la taxe est calculée comme `sousTotal / 5`. `invoice` construit séparément les
six lignes par paliers et calcule la taxe par quotient/reste sur 100.
Les deux chemins contrôlent la période et les débordements. L'appelant compare
leurs résultats ; les tests vérifient aussi des montants de référence explicites,
les frontières de paliers et des mesures maximales.
Ce contrôle ne remplace pas un audit comptable externe.

## Persistance et isolation

`billing.sqlite` possède sa propre connexion QtSql nommée, confinée au thread
créateur, avec requêtes préparées, WAL et clés étrangères. Chaque lecture de
mesure est filtrée par locataire **avant** agrégation. Les événements invalides
(durée négative, locataire absent, petite valeur négative) sont refusés sans
exception et sans insertion pour l'ancienne interface `record`. L'intégration
utilise `recordOnce`, qui renvoie un résultat durable et dédupliqué.
Une erreur SQL ou plus de 10 000 événements provoque un refus, pas une lecture
tronquée ; la période facturable est bornée à 366 jours et ne doit pas couper
un intervalle mesuré.

Le schéma contient des tables de factures, mais `invoice()` calcule le résultat
à partir des événements : aucun archivage automatique des factures n'est revendiqué.
`QPdfWriter` produit une facture PDF en mémoire, sans impression ni fichier
temporaire.

## Quotas et intégration moteur

`checkQuota` lit les plafonds persistés et renvoie `Within`, `SoftLimit` ou
`HardLimit` avec une explication. Le moteur de Steve consulte cette interface
via `IBillingEngine` dans son ordonnanceur. Un quota dur refuse ; un quota
souple autorise en signalant. Les limites d'action et de plafonds IAM restent
indépendantes : une autorisation n'est pas une réservation de capacité.

Depuis le raccordement du 10/12, l'adaptateur fournit à `checkUsageQuota`
la consommation prospective cumulative, comptes VM/réseaux et dépense annuelle
réellement mesurée. Le contrat ordonnanceur `checkQuota`, limité à une
`Capacity`, reste une barrière de capacité complémentaire ; il n'invente aucune
dépense à partir des MiB. Voir `INTEGRATION-ENGINE.md` pour les mesures, bornes
et états incertains entre bases.

Limites : aucun tarif configurable à l'exécution, pas de remises, pas de
plusieurs devises, aucun appel à un service externe. Les routes TCP facture,
recalcul et PDF exigent `nimbus:billing:read` sur le locataire authentifié.
La période et les compteurs sont simulés ; aucune mesure système réelle n'est
effectuée.
