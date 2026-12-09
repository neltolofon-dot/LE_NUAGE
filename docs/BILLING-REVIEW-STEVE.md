# Revue F10 — Facturation (Steve) vs F10 (Nel)

- **Auteur** : EDJROSSE Steve
- **Date** : 2026-12-09
- **Branche Steve** : `feat/billing` @ `5400c99` (base `origin/main` `1e555e9`)
- **Branche Nel comparée** : `origin/feat/security-console` @ `8d670be6e129fa401748e1cf2cfb093da38b66a4` (F10 introduit au commit `3bbe719 feat(billing): add integer metering tiered invoices quotas and PDF`)
- **Périmètre comparé (Nel)** : `contracts/include/nimbus/contracts/Billing.hpp` (identique au contrat commun), `nimbus-core/include/nimbus/core/billing/Metering.hpp`, `nimbus-core/src/billing/Metering.cpp`, `nimbus-core/tests/test_billing.cpp`, `database/schema/billing_001.sql`, `docs/BILLING.md`, câblage `nimbus-core/CMakeLists.txt`.
- **Périmètre comparé (Steve)** : `nimbus-core/f10-billing/` (CMake, schema SQL embarqué, `BillingDatabase`, `BillingEngine`, tests), câblage `CMakeLists.txt` + `nimbus-core/CMakeLists.txt`, `docs/PROGRESS-STEVE.md`.

Aucune branche fusionnée. Aucun code F10 réécrit.

## 1. Résumé exécutif

Les deux implémentations respectent le contrat `contracts::IMeter` / `contracts::IBillingEngine` (inchangé) et restent entières (pas de flottant). **Elles divergent sur la sémantique des quotas, la persistance facture, l'indépendance du recalcul et le raccordement réel à F3.**

| Axe | Nel (`feat/security-console`) | Steve (`feat/billing`) | Verdict |
|---|---|---|---|
| Persistance | SQLite WAL/FK/busy_timeout, prepared statements, IDs TEXT, AUTOINCREMENT, 2 connexions (Meter/BillingEngine), pas de registre de migration, pas de transaction explicite | SQLite WAL/FK/busy_timeout, prepared statements, IDs BLOB 16o (cohérent F1), 1 connexion thread-confinée, registre `schema_migrations` + checksum, transactions `BEGIN IMMEDIATE` | **Steve** (migration/versionnement, transaction, cohérence IDs F1). Nel plus simple mais sans garde de migration. |
| Mesure | `record()` void, refuse silencieusement invalide/erreur DB ; index tenant/période ; `events()` limite 10000 | `record()` void + `recordUsage()` -> `Result<void>` ; index tenant/période + contrainte UNIQUE `(tenant,resource,period_start,period_end)` (dédup) ; `events()` sans limite arbitraire | **Steve** (chemin sûr Result + dédup). Limite 10000 de Nel est défensive mais tronque silencieusement. |
| Quotas | Compare `additional` seul aux maxima (ignore l'usage déjà consommé). Plafond dépense = `additional.storageMiB * 2` (proxy arbitraire, non monétaire). Pas de table usage. | Compare `usage courant + additional` aux maxima ; plafonds dépense souple/dur comparés au `spent` réel (Money) persisté (`quota_usage`). Aucun quota configuré => `Within` explicite. | **Steve** — défaut critique côté Nel (voir §2). |
| Calculs entiers / paliers | Entier, troncature vers le bas documentée. Paliers fixes (`Rates`) ; 2 lignes par ressource (palier 1/2) explicites. `tieredAmount` clamp l'overflow à `INT64_MAX` (masque l'overflow). Somme sous-total non vérifiée overflow. | Entier, troncature vers zéro une fois par ligne/palier (`mulDiv`), politique configurable (`PricingPolicy`), overflow détecté -> erreur (`__int128` intermédiaire). Taxe tronquée une fois. | **Steve** pour sûreté overflow ; **Nel** pour lisibilité facture (lignes palier 1/2 séparées). |
| Recalcul indépendant | `independentRecompute()` appelle `invoice()` puis relit les événements et recalcule via `tieredAmount` global ; retourne erreur si divergence. **Pas totalement indépendant** (dépend du résultat `invoice()`). | `independentRecompute()` relit les événements bruts et reprix from scratch (`recomputeTotal`) sans appeler `invoice()`. | **Steve** (indépendance réelle). |
| Facture PDF | `renderPdf(const Invoice&) -> QByteArray` (en mémoire, QBuffer+QPdfWriter), `"%PDF"` vérifiable ; pas de persistance facture. | `renderInvoicePdf(const Invoice&, path) -> Result<string>` (fichier), inclut digest + note d'arrondi ; **persiste** facture+lignes (idempotent, conflit si digest différent). | **Mix** : persistance/idempotence = Steve ; retour `QByteArray` = Nel (pratique pour API/console). |
| Couverture tests | 5 tests : paliers, facture+recompute+PDF, isolation tenant + entrée invalide + période invalide, quotas soft/hard + refus invalide, persistance mesure + borne période + overflow clamp. | 8 tests : record/query, dédup même période, refus invalide, paliers/troncature (cas 1/3,2/3,3/3), facture=recompute (valeur manuelle), quotas soft/hard (dépense + capacité) + `setUsage`, PDF fichier > 500o, **intégration Scheduler F3 réel**. | **Steve** (dédup, sémantique quota usage+spent, intégration F3 réelle). Nel couvre borne période/overflow clamp. |
| Raccordement F3 | Signature `IBillingEngine` OK mais sémantique `checkQuota` incompatible avec l'usage accumulé ; aucun test d'intégration Scheduler. | Signature OK, sémantique usage+additional, testé avec `nimbus::f3::Scheduler` réel (`schedulerQuotaGateUsesRealBillingEngine`). | **Steve**. |

## 2. Défauts / risques

### Nel (à corriger avant intégration)
1. **Quota sémantiquement faux (critique)** : `checkQuota` compare `additional.cpuMilli/ramMiB/storageMiB` directement aux maxima, sans additionner l'usage courant. Deux allocations de 3000 mCPU passent chacune si `maxCpuMilli=4000`, alors que le cumul (6000) dépasse le quota. Le scheduler F3 passe la capacité demandée en `additional` ; le contrat attend une décision de quota tenant.
2. **Plafond dépense non monétaire** : `additional.storageMiB * 2` utilisé comme proxy "dépense" (soft/hard spend) — déconnecté des montants facturés (`spent`) et de la ressource CPU/RAM. Produit des faux positifs/négatifs.
3. **Recalcul pas pleinement indépendant** : appelle `invoice()` puis compare ; une erreur commune aux deux chemins (ou un biais partagé) peut passer. Le digest SHA-256 est bon, mais l'indépendance de calcul est partielle.
4. **Pas de persistance facture** : tables `invoices`/`invoice_lines` définies dans le schéma mais jamais écrites/lues. `renderPdf` rend une facture en mémoire seulement ; pas d'idempotence `(tenant, période)`, pas de conflit de digest.
5. **Overflow masqué** : `tieredAmount` retourne `INT64_MAX` sur overflow (silencieux) ; la somme `subtotal`/`total` n'est pas contrôlée contre overflow.
6. **Mesure** : `record()` avale toute erreur (invalid/prepare/exec) sans retour ; pas de dédup `(tenant,resource,period)` (double enregistrement possible). Limite `LIMIT 10000` tronque sans signal.
7. **Pas de registre de migration** : schéma recréé "IF NOT EXISTS" sans checksum/versionnement (acceptable court terme, fragile à l'évolution).
8. **Pas de test d'intégration F3 Scheduler**.

### Steve (à corriger/améliorer avant intégration)
1. **Tick de mesure périodique non branché** sur la boucle F4/réconciliation (le moteur expose `recordUsage`/`events`, mais pas de collecte automatique). Point d'intégration à coordonner.
2. **`IMeter::record()` void** avale l'erreur (contrainte d'interface) ; le chemin sûr existe (`recordUsage()`), mais les appelants via interface perdent l'erreur.
3. **`max_vms` / `max_networks` stockés mais non appliqués** dans `checkQuota` (CPU/RAM/stockage + dépense appliqués). À étendre quand l'appelant fournit le contexte.
4. **PDF rendu vers fichier** (pas de surcharge `QByteArray`) : moins pratique pour l'API/console Nel.
5. **Digest FNV-1a (non cryptographique)** : suffisant comme empreinte de cohérence interne, mais Nel utilise SHA-256 (plus robuste). À aligner selon exigence "condensat de vérification".
6. **`events()` sans borne de résultat** (peut grossir) ; la borne temporelle/volume doit être décidée.
7. **Politique par défaut différente** de celle de Nel (prix/paliers/unités) : les montants ne seront pas comparables sans une politique commune décidée.

## 3. Différences de modèle (à arbitrer, pas des bugs en soi)

- **Structure module** : Nel = `nimbus-core/src/billing` + `include/nimbus/core/billing` (style "core monolithique" Nel). Steve = `nimbus-core/f10-billing/` (style modulaire F1-F4/F11 Steve). L'arborescence cible doit suivre la convention décidée pour le dépôt.
- **IDs DB** : Nel = TEXT ; Steve = BLOB 16 octets (aligné F1). Le choix impacte la cohérence inter-bases et les helpers.
- **Granularité facture** : Nel = 6 lignes (palier 1/2 par ressource, très explicite). Steve = 1 ligne par ressource (montant = somme des paliers, détail dans le calcul). Les deux sont défendables ; la version Nel est plus lisible sur PDF.
- **Devise/taux** : différents (Nel: Rates fixes codés en dur, taxe 20% ; Steve: `PricingPolicy` configurable, taxe permille, défaut XOF/0%). Aucune n'est "fausse" isolément ; il faut **une** politique de référence.

## 4. Recommandation d'intégration unique

**Ne pas fusionner aveuglément l'une ou l'autre.** Intégrer une seule implémentation F10 sur une base commune, en reprenant les forces de chaque côté :

1. **Base de code** : partir de l'implémentation Steve (`f10-billing`, module séparé) pour la structure, la DB (migration versionnée + checksum, transaction, BLOB IDs cohérents F1, dédup usage_events, table `quota_usage`, persistance facture idempotente avec conflit de digest) **ou** porter ces garanties dans la structure retenue par Nel — mais conserver les garanties, pas seulement la forme.
2. **Corriger la sémantique quota (obligatoire)** : `checkQuota` = décision sur `usage courant + additional` (capacités) ET sur `spent` réel (plafonds souple/dur monétaires). Supprimer le proxy `storageMiB * 2`. Conserver le cas "aucun quota configuré => Within explicite". Ajouter la vérification `max_vms/max_networks` si l'appelant les fournit.
3. **Recalcul indépendant** : garder le chemin Steve (relecture événements bruts + reprix from scratch, sans appeler `invoice()`). Conserver le test d'égalité montant + digest.
4. **Overflow** : garder le comportement "erreur" (Steve) plutôt que le clamp silencieux à `INT64_MAX` (Nel). Ajouter le test de borne période (Nel) et un test d'overflow explicite.
5. **PDF** : exposer les deux formes : `renderInvoicePdf(Invoice, path)` (Steve, preuve fichier) **et** `renderPdf(Invoice) -> QByteArray` (Nel, pratique pour API/console F7/F12). Garder le digest + note d'arrondi dans le rendu.
6. **Facture** : conserver la persistance idempotente (tenant,période) + conflit sur digest différent (Steve). Les tables existent déjà côté Nel : les brancher réellement.
7. **Lisibilité facture** : adopter la présentation Nel (lignes palier 1/2 explicites par ressource) ou équivalent, car elle rend l'arrondi/palier auditable sur le PDF ; garder le calcul entier Steve.
8. **Digest** : arbitrer FNV-1a vs SHA-256. SHA-256 (Nel) est préférable si le digest est montré comme "preuve de vérification" ; FNV-1a suffit pour cohérence interne. À trancher avec Nel (propriétaire F9/crypto côté sécurité).
9. **Tests à conserver/ajouter dans la version finale** : union utile
   - Steve : dédup, `recordUsage` Result, troncature 1/3-2/3-3/3, recompute==invoice (valeur manuelle), quota avec usage cumulé + dépense réelle, **intégration réelle `nimbus::f3::Scheduler`**.
   - Nel : borne période max (366 jours), refus période invalide, overflow quantité extrême, isolation tenant (événement autre tenant ignoré), PDF commence par `%PDF`.
   - À ajouter : `max_vms/max_networks` appliqués, conflit de digest sur facture persistée, chemin "aucun quota configuré" sur Scheduler réel.
10. **Câblage F3/F4** : valider contre `nimbus::f3::Scheduler` réel (fait côté Steve) ; définir le point d'injection du tick de mesure périodique avec F4 (contrôleur réconciliation) sans casser le déterminisme.

## 5. Point de coordination requis (Nel)

- **Propriété F10** : ROADMAP assigne F10 à Nel ; cette implémentation Steve existe sur `feat/billing` à la demande explicite utilisateur. Avant toute intégration, Nel doit arbitrer : reprendre la base Steve, reprendre la base Nel corrigée, ou fusionner manuellement selon §4.
- **Contrat** : aucun changement de `contracts::Billing.hpp` des deux côtés (confirmé). OK.
- **Fichiers à ne pas écraser** : `nimbus-core` de Nel contient aussi F5/F6/F8/F9/F12 ; l'intégration doit se limiter au module F10 + câblage CMake ciblé.
- **Politique tarifaire de référence** (prix, paliers, taxe, devise) : à fixer une seule fois (actuellement différente).

## 6. État de validation (preuves)

- **Steve (`feat/billing`, 5400c99)** : build `-DNIMBUS_WERROR=ON` OK ; `ctest --test-dir build-debug --output-on-failure` **20/20 PASS** (incl. `f10.billing` 8 sous-tests + `f3.scheduler` existant). ASan/UBSan non disponibles sur MinGW/Qt 6.12.1 (non exécutés).
- **Nel (`8d670be`/`3bbe719`)** : non recompilé par Steve dans cette revue (analyse statique du code + tests lus). Les résultats revendiqués par Nel doivent être relus dans `docs/PROGRESS-NEL.md`.

## 7. Conclusion

**Recommandation : intégrer une base unique en corrigeant d'abord le défaut critique de quota Nel (usage cumulé + dépense réelle) et en conservant les garanties de persistance/recompute/intégration-F3 de Steve.** Aucun merge réalisé. Aucun code F10 réécrit par cette revue.
