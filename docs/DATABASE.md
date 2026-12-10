# Persistance SQLite — schéma prévu

**État : IAM, API et audit implémentés ; autres bases à réaliser.** F5 utilise `IamStore` et le
schéma dédié `database/schema/iam_001.sql`, miroir du schéma exécutable dans
`IamStore.cpp`. Les tests créent de vraies bases temporaires, les ferment et les
rouvrent. Le grand schéma initial `001_initial.sql` reste une spécification du
projet complet, pas une migration générale déjà intégrée.

Utiliser QtSql, requêtes préparées et paramètres liés ; ne jamais concaténer une entrée client dans SQL. Activer les clés étrangères, WAL, délai d’attente borné et transactions courtes. Un seul writer sérialisé par base ; chaque connexion reste dans son thread.

Dans IAM, les jetons sont stockés sous forme d'empreintes SHA-256, pas en clair.
L'émission de la délégation et de sa session est transactionnelle. Les plafonds
CPU/RAM/stockage et utilisateur sont persistés. Toute erreur de chargement de
politique rend l'autorisation indisponible : ne jamais ignorer une politique
corrompue, notamment un refus. Le provisionnement est local et doit être scellé.

F7 utilise `database/schema/api_001.sql`, miroir du schéma exécutable dans
`nimbus-api/src/Server.cpp`. `api_meta` conserve le seuil temporel anti-recul ;
`api_nonces` conserve les nonces jusqu'à la fin de leur fenêtre d'admissibilité,
avec index d'expiration ; `api_commands` contient l'empreinte métier liée à
l'acteur, le résultat non sensible et son état de livraison d'audit.
Les clés de signature et jetons de session ne sont pas persistés dans cette
base. États : 0 incertain, 2 résultat connu/audit en attente, 1 terminé/audité.
Ne pas supprimer une réservation incertaine pour permettre une nouvelle
tentative. Voir `INTEGRATION-SECURITY.md` pour les limites inter-bases.

F9 utilise `database/schema/audit_001.sql` : `audit_events` contient la chaîne,
`audit_head` la tête authentifiée et `audit_anomalies` les alertes. Le condensat
de ces alertes est inclus dans la tête signée ; les origines de référence sont
dérivées des événements vérifiés, pas d'une table auxiliaire non authentifiée.
La clé HMAC reste externe, distincte de celle des comptes. Ajout de l'événement,
détection et mise à jour de tête sont dans une transaction locale.
Le provisionnement n'initialise que les chemins neufs ; un fichier existant
dont les tables ont été supprimées est refusé. Une ancienne copie complète
valide reste indétectable sans ancre de fraîcheur externe.

F9 ajoute sans effacer les données F7 `api_audit_meta` et
`api_audit_delivery`. La preuve de fin expurgée est persistée dans la même
transaction que le résultat et l'état 2. Une reprise conserve ses champs
originaux ; une preuve corrompue ou incompatible avec l'acteur/résultat est
refusée. Les nouvelles tentatives sont réautorisées séparément.

## Répartition et schéma logique

Chaque ligne décrit la cible initiale, pas la liste exacte des migrations déjà
exécutées. Les schémas IAM/API dédiés ci-dessus font autorité pour leur état
actuel : identifiants en texte hexadécimal de 128 bits, dates en `Tick` entier.
Les références inter-bases sont vérifiées par les services, pas par des clés
étrangères SQLite inexistantes entre bases indépendantes.

| Base / propriétaire | Table | Colonnes principales et contraintes prévues |
|---|---|---|
| iam.sqlite / Nel F5 | tenants | id PK, nom, état |
| iam.sqlite | projects | id PK, tenant_id, nom ; unicité tenant/nom |
| iam.sqlite | users | id PK, tenant_id, nom, key_id unique, référence protégée de clé, état, dernière activité |
| iam.sqlite | groups | id PK, tenant_id, nom, membres validés ; unicité tenant/nom |
| iam.sqlite | roles | id PK, tenant_id, nom, plafond de permissions |
| iam.sqlite | policies | id PK, tenant_id, version, nom, document JSON validé, attachements validés |
| iam.sqlite | role_assumptions | id PK, tenant_id, role_id, user_id, issued_at, expires_at, nonce, revoked |
| iam.sqlite | sessions | id PK, tenant_id, user_id, rôle optionnel, niveau, émission, expiration, révocation |
| api.sqlite / API Nel | nonces | principal_id, nonce, expires_at ; PK composite, insertion atomique anti-rejeu |
| api.sqlite | idempotency_keys | tenant_id, clé, empreinte de demande, état, réponse sûre, expiration ; PK tenant/clé |
| engine.sqlite / Steve F1–F4/F11 | hosts | id PK, zone, capacité CPU/RAM/disque, état |
| engine.sqlite | resources | id PK, tenant_id, project_id, kind, nom, tags, création |
| engine.sqlite | resource_specs | resource_id PK/FK, désiré, image, gabarit, capacité, zone, contraintes, génération |
| engine.sqlite | resource_status | resource_id PK/FK, observé, depuis, détail sûr, historique, génération observée |
| engine.sqlite | networks | id PK/FK ressource, tenant_id, CIDR canonique, appairages et consentements validés |
| engine.sqlite | subnets | id PK, tenant_id, network_id FK, CIDR ; contrôles de chevauchement |
| engine.sqlite | ip_allocations | tenant_id, subnet_id FK, adresse, resource_id, réservé, expiration ; unique subnet/adresse |
| engine.sqlite | security_groups | id PK/FK ressource, tenant_id, network_id |
| engine.sqlite | security_group_rules | id PK, group_id FK, sens, protocole, ports, CIDR, stateful |
| engine.sqlite | volumes | id PK/FK ressource, tenant_id, taille MiB, attachement |
| engine.sqlite | deployments | id PK/FK ressource, tenant_id, nombre désiré, gabarit, autoscaling, santé, état rollout |
| engine.sqlite | placements | resource_id PK/FK, tenant_id, host_id FK, stratégie, explication, priorité, date |
| audit.sqlite / Nel F9 | audit_log | séquence PK, date, tenant/acteur optionnels, méthode, chemin, origine, résultat, politique, hash requête, hash précédent, HMAC |
| billing.sqlite / Nel F10 | usage_events | séquence PK, tenant_id, resource_id, période, gabarit, cpu_seconds, storage_mib_seconds, traffic_mib ; déduplication |
| billing.sqlite | quotas | tenant_id PK, maxima entiers, seuils souples/durs |
| billing.sqlite | invoices | id PK, tenant_id, période, sous-total, taxe, total, digest ; unicité période/version |
| billing.sqlite | invoice_lines | id PK, invoice_id FK, libellé, quantité, prix unitaire, montant entiers |
| secrets.sqlite / Nel F8 | secrets | id PK, tenant_id, nom, version courante, création/rotation ; unique tenant/nom |
| secrets.sqlite | secret_versions | secret_id FK, version, nonce, ciphertext, tag GCM, actif, création ; PK secret/version |
| secrets.sqlite | tenant_keys | tenant_id, version, clé enveloppée, nonce/tag, référence clé maîtresse ; PK tenant/version |
| engine.sqlite / Steve | chaos_events | séquence PK, date, type, sujet, détail JSON sûr, graine/flux de rejeu |
| chaque base / son propriétaire | migrations | version PK, nom, checksum, date d’application |

Les appartenances et attachements IAM doivent être persistés sans ambiguïté (documents validés dans ce schéma initial, ou normalisation coordonnée ultérieure). Indexer toutes les recherches par `(tenant_id, id)` et les périodes/expirations utiles. Vérifier contraintes de domaine : capacités non négatives, périodes ordonnées, ports bornés, nombres d’instances valides. Les objets globaux hôtes ne deviennent pas lisibles sans autorisation explicite.

## Migration et transactions

Prévoir une migration **`001_initial.sql` par base**, détenue par son responsable ; ce document ne crée aucun fichier SQL. Appliquer version et checksum dans une transaction, refuser version inconnue ou migration modifiée ; sauvegarder et tester la reprise avant évolution.

Allocation IP, vérification de capacité et réservation de placement doivent être atomiques dans `engine.sqlite` : contrôle puis écriture dans la même transaction. Nonce : insertion unique atomique dans `api.sqlite`. Idempotence : même tenant/clé et même empreinte donnent le même effet ; empreinte différente donne Conflict.

WAL ne transforme pas six bases en transaction globale. L’audit impose l’échec fermé, mais son échec après commit du moteur ne peut être annulé magiquement. **Point d’intégration à résoudre** : journal durable d’intentions/outbox et protocole de reprise coordonné, audit de l’intention avant effet et finalisation après effet, sans annoncer succès avant trace durable. Tester crash à chaque frontière ; pas de garantie d’atomicité inter-bases revendiquée au socle.

## Argent, unités et arrondi

`Money`, prix, quantités, sous-total, taxe et total utilisent des entiers signés 64 bits ; pas de float pour l’argent. Les taux rationnels utilisent numérateur/dénominateur entiers avec dénominateur positif ; contrôler les débordements avant multiplication et somme.

Conformément à `Billing.hpp` : sommer d’abord les unités exactes du palier/de la ligne ; appliquer la conversion rationnelle puis **tronquer vers zéro une seule fois par ligne**. `InvoiceLine.amount = quantity × unitPrice` dans l’unité entière retenue ; aucun arrondi à chaque échantillon. Le total est la somme des lignes et de la taxe entière calculée suivant la même convention documentée. Figer tarifs, unités, périodes et ventilation des paliers avant implémentation ; le recalcul indépendant doit retrouver exactement les montants.

## Confidentialité et accès

Le tenant vient d’`AuthContext`, jamais d’un champ client. Toutes les requêtes métier sont filtrées avant recherche. Console et Chacal utilisent `IApiClient`, l’API n’ouvre pas `engine.sqlite`. Secrets : AES-256-GCM via OpenSSL EVP, clés propres au tenant enveloppées ; clé maîtresse hors base et hors dépôt. Ni clair, ni condensat de valeur secrète dans audit/erreurs/snapshots. Les exports CSV neutralisent les préfixes de formule.
