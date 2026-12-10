# Revue F10 — facturation : Steve (`feat/billing`) vs Nel (`feat/security-console`)

- **Auteur** : EDJROSSE Steve
- **Date** : 2026-12-10 (révision 3)
- **Objet** : comparaison demandée avec F10 au commit `8d670be6e129fa401748e1cf2cfb093da38b66a4`, puis **addendum sur l'état courant** de la branche, qui a été réécrite pendant la revue (§12).
- **Base Steve** : `feat/billing` @ `5400c99` (`feat(f10): add metering quotas and billing engine`), issue de `origin/main` `1e555e9`.
- **Base Nel demandée** : `origin/feat/security-console` @ `8d670be` ; F10 introduit par `3bbe719 feat(billing): add integer metering tiered invoices quotas and PDF`.
- **État courant Nel constaté** : `origin/feat/security-console` @ `ed98359`, `origin/main` @ `bb2edc7` (F10 réécrit et raccordé API/console).
- **Contrat** : `contracts/include/nimbus/contracts/Billing.hpp` est **identique** sur `main`, `feat/billing` et `feat/security-console` (vérifié par `git diff`). Aucun changement de contrat n'est proposé ici.

Aucune branche fusionnée. Aucun code F10 réécrit. Aucun fichier de Nel modifié.
Les deux implémentations compilent et leurs tests passent au périmètre `8d670be` (preuves §8) : **des tests verts ne valident pas les défauts de sémantique ci-dessous**.

> **Lecture recommandée** : §1 à §6 décrivent strictement `8d670be`, comme demandé. La branche ayant avancé (F10 réécrit, quotas cumulatifs raccordés, tests étendus), la **recommandation finale est en §7 et §12**, et elle retient l'implémentation courante de Nel — et non la base Steve. La révision 2 de ce document (base Steve) est historiquement justifiée sur `8d670be` seul, mais périmée depuis.

## 0. Décision demandée à Nel

F10 lui appartient (ROADMAP). La recommandation unique est : **garder son implémentation F10 courante (`ed98359` / `bb2edc7`) comme base unique, y porter trois garanties de `feat/billing` (migrations versionnées, archivage de facture, tests d'intégration F3), et archiver `feat/billing` sans le fusionner.** Détail et séquence en §7 ; message en §10.

## 1. Comparaison à `8d670be` (périmètre demandé)

| Axe | Nel `8d670be` | Steve `feat/billing` | Verdict sur ce périmètre |
|---|---|---|---|
| Persistance / migrations | Schéma créé en dur dans le `.cpp` (`Metering.cpp:22-40`), `CREATE TABLE IF NOT EXISTS`, **aucun registre de migration** ; `database/schema/billing_001.sql` **jamais lu** ; IDs TEXT ; 2 connexions pour la même base | `BillingDatabase` dédié : WAL/FK/busy_timeout 5 s, **migrations versionnées + checksum** (`BillingDatabase.cpp:167-216`), transaction `BEGIN IMMEDIATE` (`:67-89`), confinement de thread (`:144-150`), IDs BLOB 16 o (cohérents F1), schéma unique compilé depuis `schema/001_initial.sql` | **Steve** |
| Mesure / dédup | `record()` avale toute erreur (`:94-111`), **aucune déduplication** (index absent) ; `events()` **`LIMIT 10000` silencieux** (`:119`) ; filtre de période par inclusion | `recordUsage()` rend un `Result` (`:232-264`), index unique `(tenant, resource, period_start, period_end)` (`001_initial.sql:29-30`) ; `events()` sans limite ; filtre par inclusion (même défaut) | **Steve**, sauf le filtre de période (défaut commun) |
| Quotas | Compare `additional` seul aux maxima, **ignore l'usage cumulé** (`:275-283`) ; `maxVms`/`maxNetworks` lus mais **jamais utilisés** ; plafonds monétaires = **`additional.storageMiB * 2`** (`:284-289`) | Compare `usage courant + additional` (`:483-496`) et `spent` persisté (`:500-504`) ; `maxVms`/`maxNetworks` non applicables via `Capacity` (limite du contrat) ; pas de réservation atomique | **Steve** sur la sémantique |
| Calculs entiers / paliers | Entier, troncature documentée ; 6 lignes (palier 1/2) donc **`amount == quantity × unitPrice`** ; produits et `subtotal*20` **non contrôlés**, clamp après overflow indéfini (`:143-154`) | `mulDiv` en `__int128` + erreur d'overflow (`:60-81`), `addMoney` contrôlé ; **une ligne par ressource → `amount ≠ quantity × unitPrice`** (`:155-159`) : invariant documenté violé | **Nel** pour la forme ; **Steve** pour l'arithmétique |
| Facture PDF | `renderPdf(Invoice) -> QByteArray` mémoire ; **pas de sous-total/taxe/digest/devise**, pas de fichier, erreurs `QPdfWriter` peu vérifiées (`:293-326`) | `renderInvoicePdf(Invoice, path)` fichier, sous-total/taxe/total/digest/note d'arrondi (`:621-698`) ; pas de variante mémoire | **Mixte** |
| Recalcul indépendant | Recalcule via `tieredAmount()` après `invoice()` (`:226-254`) : chemin arithmétique distinct, dépend du résultat | Relit les événements mais réutilise **exactement** `sumUsage()` + `priceTiered()` (`:203-223`, `:343-349`) : quasi-tautologique | **Nel** |
| Persistance facture | Tables `invoices`/`invoice_lines` créées, **jamais écrites ni lues** ; `docs/BILLING.md:47-49` affirme le contraire | `persistInvoice()` idempotent (même digest = no-op, digest différent = `Conflict`), `storedInvoice()` (`:524-619`) ; **non couvert par les tests livrés** | **Steve**, une fois testé |
| Tests | 5 cas ; encode le proxy `storageMiB*2` ; pas d'intégration F3 ; pas de persistance facture | 8 cas dont dédup, troncature 1/3-2/3-3/3, quotas usage+dépense, **intégration `nimbus::f3::Scheduler` réelle** ; persistance facture non testée | **Steve**, à compléter |
| Raccordement F3 | Signature compatible ; **jamais injecté** dans `Scheduler` (seuls `FakeQuota`/`LocalQuota` de test existent) | Testé avec le vrai `Scheduler` ; usage injecté à la main → **gate non effectif en production** | **Steve** au niveau interface ; aucun au niveau production |

## 2. Périmètre et méthode

- Perimeter Nel `8d670be` : `nimbus-core/include/nimbus/core/billing/Metering.hpp`, `nimbus-core/src/billing/Metering.cpp`, `nimbus-core/tests/test_billing.cpp`, `database/schema/billing_001.sql`, `docs/BILLING.md`, câblage CMake.
- Perimeter Steve : `nimbus-core/f10-billing/` (`BillingDatabase`, `BillingEngine`, schéma, CMake, tests), câblages `nimbus-core/CMakeLists.txt` et `CMakeLists.txt`.
- Méthode : `git fetch --all --prune`, lecture intégrale, **compilation des deux branches et exécution des tests** (Windows/MinGW), puis **sondes jetables non versionnées** pour les comportements non testés.
- Addendum §12 : lecture du diff `8d670be..ed98359` (F10 réécrit), des points d'intégration `nimbus-api/src/RealCloudEngine.cpp`, **compilation et exécution de la suite F10 livrée sur `bb2edc7`** ; pas de sonde nouvelle sur cet état.
- Hors périmètre : F1–F9/F11/F12, contrat `Billing.hpp`, fusion, réécriture F10, suite complète des branches.

## 3. Défauts — Nel à `8d670be`

1. **Critique — quota non cumulatif.** `checkQuota` compare la demande seule (`Metering.cpp:275-283`). Sonde : deux demandes de 3 000 mCPU sont **toutes deux `Within`** avec `maxCpuMilli = 4000`. Le `Scheduler` F3 transmet la capacité demandée en `additional` (`f3-scheduler/src/Scheduler.cpp:106`) ; sans usage courant, deux placements successifs dépassent le quota. Aucune table d'usage n'existe alors.
2. **Critique — plafonds monétaires faux.** `softSpendLimit`/`hardSpendLimit` comparés à `additional.storageMiB * 2` (`:284-289`), proxy sans rapport avec l'argent facturé. Sonde : `soft = 120`, demande de 61 MiB → `SoftLimit`, CPU/RAM ignorés.
3. **Élevé — facture jamais persistée.** Tables créées (`:33-39`) mais aucun `INSERT` ; sonde : 0 ligne après `invoice()`. `docs/BILLING.md:47-49` affirme le contraire ; l'unicité `(tenant, période)` n'est jamais sollicitée.
4. **Élevé — troncature silencieuse.** `events()` applique `LIMIT 10000` (`:119`). Sonde : 10 005 mesures → 10 000 facturées, sous-total 79 820 au lieu de 79 860 (hors taxe).
5. **Élevé — aucune déduplication.** Aucun index unique ; un rejeu **double-facture**, contrairement à `docs/DATABASE.md` (« déduplication »).
6. **Moyen — erreurs avalées.** `record()` abandonne sans trace sur entrée invalide, `prepare` ou `exec` en échec (`:94-111`).
7. **Moyen — overflow mal traité.** Produits calculés avant contrôle dans `tieredAmount` (`:143-154`) : le test « overflow » ne passe que par repli GCC en `-O0` (**comportement indéfini**). `subtotal * 20` (`:220`) et `storageMiB * 2` non contrôlés ; retour `INT64_MAX` qui masque l'erreur.
8. **Moyen — pas de registre de migration.** Schéma inline ; une base ancienne n'est ni détectée ni refusée. Trois sources divergent : code (`:22-40`), `billing_001.sql` (jamais lu), commentaire de `001_initial.sql:7`.
9. **Moyen — PDF incomplet.** Pas de sous-total, taxe, devise ni digest ; pas d'écriture ; contrôles `QPdfWriter`/`QPainter` limités (`:293-326`).
10. **Faible — bornes incohérentes.** `invoice()` refuse > 366 j (`:177`) ; `independentRecompute()` non borné (`:229`), refus indirect via `invoice()`.
11. **Faible — modèle.** IDs TEXT, deux connexions pour une base, `setQuota()` sans validation (maximum négatif = « illimité » implicite).

## 4. Défauts — Steve (`feat/billing`)

1. **Critique — invariant `InvoiceLine` violé.** `priceTiered` renvoie `quantity` = total facturé et `unitPrice` = prix du **premier** palier (`BillingEngine.cpp:155-159`). Sonde : 3 700 s CPU → `quantity=3700`, `unitPrice=2`, `amount=7300`, produit `7400`. Contredit `Billing.hpp:58` et `docs/DATABASE.md`, et rend PDF/audit trompeurs.
2. **Élevé — recalcul « indépendant » tautologique.** `computeInvoice` et `recomputeTotal` partagent `sumUsage()` **et** `priceTiered()` (`:163-223`, `:297-337`) : ne détecte qu'une divergence de lecture/période, jamais une erreur de tarification.
3. **Élevé — quota inopérant en production.** `checkQuota` s'appuie sur `quota_usage`, alimenté uniquement par `setUsage()` (`:406-431`), appelé nulle part hors tests. Aucun lien F1/F4 : table vide ⇒ tout passe `Within`.
4. **Élevé — vérification sans réservation (TOCTOU).** `checkQuota` lit puis décide sans réserver (`:483-486`) ; deux placements concurrents peuvent dépasser ensemble. L'atomicité « contrôle puis écriture » de `docs/DATABASE.md` n'est pas assurée entre `engine.sqlite` et `billing.sqlite`.
5. **Moyen — dédup silencieuse en cas de conflit.** `INSERT OR IGNORE` + `Result` `Ok` (`:242-244`) : une mesure de même clé mais de valeurs différentes est ignorée sans le dire (sonde).
6. **Moyen — agrégation non contrôlée.** `sumUsage()` additionne des `int64` sans contrôle (`:163-175`).
7. **Moyen — `maxVms`/`maxNetworks` non appliqués** (`:491-496`) ; `Capacity` ne porte que CPU/RAM/stockage (`Types.hpp:132-136`) : limite contractuelle, à traiter avec Nel.
8. **Moyen — politique tarifaire non persistée.** `PricingPolicy` est un paramètre de constructeur (`BillingEngine.hpp:49-55`), absent de la base et du digest : une facture persistée n'est pas recalculable si la politique par défaut change.
9. **Moyen — digest faible et encodage ambigu.** FNV-1a 64 bits (`:177-201`) ; concaténation par séparateurs ambiguë si un libellé contient `|`, `:` ou `@`.
10. **Faible — PDF fichier uniquement** (`:621-698`), devise prise dans `policy_`.
11. **Faible — typage.** Identifiants de facture/ligne réutilisant `ResourceId` (`:539`, `:567`).
12. **Faible — migrations.** `applied_at` figé à `0` (`BillingDatabase.cpp:212`) ; table `schema_migrations` alors que `docs/DATABASE.md` documente `migrations` (nom déjà utilisé par F1 : incohérence documentaire à trancher).
13. **Faible — couverture manquante.** `persistInvoice`, `storedInvoice`, `syncSpent` non testés ; pas de test de sensibilité du digest ni de chemin « aucun quota » via le `Scheduler`.

## 5. Défauts communs au périmètre `8d670be`

1. **Filtre de période par inclusion.** `period_start >= from AND period_end <= to` (Nel `:118`, Steve `:274`) : une mesure 0–1000 est **ignorée** pour une facture [500, 1000] (sonde des deux côtés) → sous-facturation silencieuse.
2. **Aucun raccordement production** (au commit comparé) : `nimbus-api`/`nimbus-console` n'appellent pas F10 ; `hotes/src/Scenes.cpp:370-410` utilise un `LocalQuota`.
3. **Pas de politique tarifaire de référence** : prix, unités, paliers et taxe diffèrent (Nel : CPU par 60 s, taxe 20 % fixe ; Steve : CPU par seconde × échelle, taxe en pour-mille, défaut 0 %).
4. **Quotas `vms`/`networks` non applicables** via `checkQuota(tenant, Capacity)`.
5. **Aucune atomicité contrôle/réservation** entre placement et facturation.

## 6. Différences de modèle (à arbitrer)

- Emplacement : `nimbus-core/f10-billing/` (Steve, style modulaire) vs `nimbus-core/{src,include}/.../billing/` (Nel, style monolithe).
- Granularité : 6 lignes explicites (Nel) vs 1 ligne par ressource (Steve).
- IDs : TEXT (Nel) vs BLOB 16 o (Steve) ; à aligner sur la convention de la branche qui porte l'intégration (TEXT chez Nel).
- Unité CPU : 60 s (Nel) vs seconde × échelle (Steve).
- Taxe : 20 % fixe (Nel) vs `taxPermille` configurable (Steve).
- Digest : SHA-256 64 hex (Nel) vs FNV-1a 16 hex (Steve).
- PDF : mémoire (Nel) vs fichier (Steve).

## 7. Recommandation d'intégration unique (révisée)

**Retenir l'implémentation F10 courante de Nel (`origin/feat/security-console` @ `ed98359`, déjà intégrée dans `main` `bb2edc7`) comme implémentation unique.** Ne pas fusionner `feat/billing` en l'état ; archiver la branche comme source de garanties et de tests à porter.

### 7.1 Pourquoi la base Nel courante, et non `feat/billing`

La recommandation de la révision 2 (base Steve) reposait sur `8d670be`, où Nel n'avait ni usage, ni dédup, ni persistance, ni raccordement. Depuis, Nel a réécrit F10 : factures par gabarit et par palier respectant `amount = quantity × unitPrice`, arithmétique contrôlée, recalcul indépendant par formule fermée, déduplication durable, refus des périodes qui coupent un intervalle, borne d'événements refusée au-delà de 10 000, quotas projetés (capacités + `vms`/`networks` + dépense réelle) et **raccordement réel à l'API/console** (`RealCloudEngine.cpp:432`, `:460-494`, `:573`). `feat/billing` reste structurellement en retrait sur la facture elle-même (invariant violé, recalcul tautologique) et n'est raccordé nulle part.

### 7.2 Éléments de `feat/billing` à porter (P1, non bloquants)

1. **Migrations versionnées + checksum.** Ajouter un registre (nom à aligner avec `docs/DATABASE.md` / F1) et refuser un schéma modifié, au lieu du `CREATE TABLE IF NOT EXISTS` inline. C'est la garantie la plus utile de `feat/billing`.
2. **Archivage de facture (décision produit).** Les tables `invoices`/`invoice_lines` existent déjà chez Nel mais ne sont jamais écrites. Si l'archivage est requis, reprendre `persistInvoice`/`storedInvoice` de `feat/billing` (idempotence par digest, `Conflict` si digest différent) en respectant le modèle TEXT de la branche. Sinon, documenter explicitement l'absence d'archivage (déjà fait dans `docs/BILLING.md` courant) et retirer ou marquer les tables.
3. **Tests à porter** : intégration directe `nimbus::f3::Scheduler` + `BillingEngine` réel, conflit de digest sur facture persistée, aller-retour `storedInvoice`, et un test qui vérifie la **détection** d'une divergence de recalcul (injection d'une ligne erronée).
4. **Tarifs configurables** : à ne porter que si le besoin produit est confirmé ; sinon conserver les `Rates` constants (documentés) de Nel. Une politique configurable non persistée serait un risque d'auditabilité (défaut §4.8).

### 7.3 À ne pas faire

- Ne pas fusionner `feat/billing` tel quel : il violerait l'invariant de ligne, dupliquerait F10 dans `nimbus-core` et laisserait un second moteur non utilisé.
- Ne pas modifier unilatéralement `Billing.hpp` (aucun besoin identifié : `verificationDigest` suffit pour l'archivage).
- Ne pas réécrire F10 chez Nel dans le cadre de cette revue.

### 7.4 Séquence proposée

1. Nel arbitre : base courante retenue, archivage facture oui/non, tarifs figés ou configurables.
2. Steve fournit les patches P1 sur une branche dédiée, sans toucher aux fichiers de Nel, ou des propositions relues par Nel.
3. Nel intègre, puis exécute la suite complète (Debug/ASan) et vérifie la non-régression API/console.
4. Suppression/archivage de `feat/billing` une fois les ports intégrés.

> Si, contrairement à l'état constaté, l'arbitrage portait uniquement sur `8d670be`, alors les correctifs P0 de la révision 2 resteraient nécessaires côté Nel (quota cumulatif, dépense réelle, dédup, persistance, bornes). Ce cas n'est plus d'actualité.

## 8. Preuves de validation

Environnement : Windows 11, Qt 6.12.1 MinGW 64, GCC 15.1.0, CMake 3.30.5, Ninja ; OpenSSL 3.4.1 (`C:\Qt\Tools\mingw1510_64\opt`).

```powershell
$env:PATH = 'C:\Qt\Tools\mingw1510_64\bin;C:\Qt\Tools\mingw1510_64\opt\bin;C:\Qt\Tools\CMake_64\bin;C:\Qt\Tools\Ninja;C:\Qt\6.12.1\mingw_64\bin;' + $env:PATH
cmake -S . -B build-review -G Ninja -DCMAKE_BUILD_TYPE=Debug `
      -DCMAKE_PREFIX_PATH=C:/Qt/6.12.1/mingw_64 `
      -DOPENSSL_ROOT_DIR=C:/Qt/Tools/mingw1510_64/opt `
      -DNIMBUS_BUILD_CONSOLE=OFF -DNIMBUS_BUILD_HOTES=OFF -DNIMBUS_BUILD_CHACAL=OFF
# pour bb2edc7 : -DNIMBUS_BUILD_HOTES=ON (le moteur API réel l'exige)
cmake --build build-review --target test_billing          # feat/billing
cmake --build build-review --target test-core-billing     # feat/security-console @ 8d670be, puis main @ bb2edc7
.\build-review\test_billing.exe        # 8 cas : 10 passed, 0 failed, 412 ms
.\build-review\test-core-billing.exe   # 8d670be :  5 cas :  7 passed, 0 failed, 354 ms
                                       # bb2edc7 : 10 cas : 12 passed, 0 failed, 1 037 ms
```

- **Steve** : 8/8 cas passent, dont `schedulerQuotaGateUsesRealBillingEngine` (vrai `nimbus::f3::Scheduler` + vrai `BillingEngine`) ; `BillingEngine.cpp` compile sans avertissement en `-Wall -Wextra`.
- **Nel `8d670be`** : 5/5 cas passent ; `Metering.cpp` compile sans avertissement en `-Wall -Wextra`. `-Werror` non activé dans ces builds : je ne revendique pas la recompilation `-Werror` complète annoncée dans sa note. Les avertissements `QFontDatabase`/`QTemporaryDir` sont liés au déploiement Qt local.
- **Nel courant `bb2edc7`** : compilation de `nimbus-core`, `f1`–`f4`, `f11` et `test-core-billing` sans avertissement `-Wall -Wextra` ; **12 passed, 0 failed, 1 037 ms** (10 cas, dont overflow cumulé, paliers/arrondi, déduplication durable, isolation locataire, quotas souple/dur, persistance). Le build exige `-DNIMBUS_BUILD_HOTES=ON` (le moteur API réel le requiert) avec `CONSOLE=OFF`, `CHACAL=OFF`.
- **Sondes jetables** (worktrees temporaires, non versionnées) :
  - Steve : `persistInvoice` aller-retour OK + conflit → `Conflict` ; ligne CPU `quantity=3700, unitPrice=2, amount=7300, produit=7400` ; mesure 0–1000 ignorée pour [500, 1000] ; `spent == hard` refusé alors que capacité == max autorisée ; doublon de clé à valeurs différentes → `Ok` silencieux.
  - Nel `8d670be` : deux demandes de 3 000 mCPU acceptées avec maximum 4 000 ; `SoftLimit` par 61 MiB avec `soft=120` ; `invoices`/`invoice_lines` à 0 ligne ; 10 005 mesures → 10 000 facturées (sous-total 79 820) ; mesure à cheval ignorée.
- **Non exécuté** : ASan/UBSan/TSan (indisponibles dans cette chaîne), suite complète des branches, scénarios console/API, tests de concurrence. Les comportements de l'état courant `bb2edc7` décrits en §12 sont établis par lecture du code et par la suite F10 livrée, sans sonde supplémentaire : les lignes « corrigé » y sont des constats de code, pas des tests adverses rejoués sur cet état.

## 9. État Git constaté (2026-12-10)

| Réf | SHA | Remarque |
|---|---|---|
| `origin/main` | `bb2edc7` | PR #4 fusionnée ; contient F10 réécrit et raccordé |
| `main` local | `bb2edc7` | à jour |
| `feat/billing` = `origin/feat/billing` | `5400c99` | implémentation Steve, inchangée |
| `origin/feat/security-console` | `ed98359` | F10 réécrit, API/console raccordées |
| `origin/feat/quality-assurance` | `7671aa2` | portabilité Windows + livraison |
| `origin/feat/cloud-engine` | `c2dced7` | branche moteur |

`git fetch --all --prune` exécuté. Les commits F10 postérieurs à `8d670be` incluent notamment `8cc1b3b` (`feat: add real TCP defense scenarios and harden billing and network boundaries`), `0410740` (`feat(api): integrate real engine and audited application workflows`) et, pour la console, `d6870ee`/`d0623e0`.

## 10. Message à Nel

**Objet : F10 — je retire ma proposition de base `feat/billing` ; ton implémentation courante est la bonne base.**

- J'ai comparé `feat/billing` à ton F10 **à `8d670be`** comme demandé. À ce commit, les défauts étaient réels : quota non cumulatif, dépense simulée par `storageMiB × 2`, factures non persistées, `LIMIT 10000` silencieux, pas de dédup.
- J'ai ensuite constaté que ta branche avait avancé (`ed98359`, `bb2edc7`) : ces points sont corrigés (quotas projetés via `checkUsageQuota` et l'adaptateur `RealCloudEngine`, dépense issue de la facture réelle, dédup `usage_keys`, refus au-delà de 10 000, périodes à cheval refusées, arithmétique contrôlée, lignes par gabarit conformes à `amount = quantity × unitPrice`, recalcul réellement indépendant). **Ma recommandation change : garde ton implémentation comme base unique ; n'intègre pas `feat/billing`.**
- Trois écarts restent utiles à traiter : (1) `database/schema/billing_001.sql` n'est plus à jour (il n'a pas `usage_keys`) et n'est pas utilisé par le code ; (2) pas de registre de migration/checksum ; (3) décision à prendre sur l'archivage des factures (`invoices`/`invoice_lines` existent mais ne sont jamais écrites). Je peux fournir les patches et les tests correspondants (intégration `Scheduler` directe, conflit de digest, aller-retour `storedInvoice`, détection d'une divergence de recalcul).
- Aucune fusion effectuée, aucun de tes fichiers modifié. Détails et preuves en §7, §8 et §12.

## 11. Limites de cette revue

- Analyse statique + tests ciblés F10 ; pas d'audit comptable externe, pas de charge ni de concurrence multi-processus.
- Les montants cités dépendent des politiques tarifaires respectives, non arbitrées.
- Les sondes sont des preuves locales jetables, pas des tests de non-régression livrés.
- Aucun jugement sur F5–F9/F11/F12, hors raccordement F10.

## 12. Addendum — état courant de F10 (`8d670be` → `ed98359`/`bb2edc7`)

Analyse statique du diff (`nimbus-core/src/billing/Metering.cpp` : +340/−91), des points d'appel API, **plus compilation et exécution de la suite F10 livrée sur `bb2edc7`** (12 passed, 0 failed, 1 037 ms). Les lignes « corrigé » ci-dessous sont établies par lecture du code ; la suite livrée constate qu'elles ne régressent pas, elle ne les teste pas toutes de façon adverse.

| Point relevé à `8d670be` | État courant | Preuve |
|---|---|---|
| Quota non cumulatif | **Corrigé en production** : `checkUsageQuota(projected)` et adaptateur qui agrège CPU/RAM/stockage, `vms`/`networks` depuis `ResourceStore` et `spent` depuis la facture sur 366 j | `Metering.hpp:52-55`, `Metering.cpp:438-487`, `RealCloudEngine.cpp:460-494`, `:1091`, `:1245` |
| Dépense = `storageMiB * 2` | **Corrigé** : `projected.spent` comparé aux plafonds souple/dur | `Metering.cpp:480-485` |
| Facture jamais persistée | **Toujours absent**, mais désormais **documenté** comme non revendiqué | `docs/BILLING.md:54-55` |
| `LIMIT 10000` silencieux | **Corrigé** : `LIMIT 10001` puis refus si > 10 000 | `Metering.cpp:149`, `:168` |
| Pas de déduplication | **Corrigé** : `usage_keys` + `recordOnce(key, event)`, `Conflict` si charge différente | `Metering.cpp:47-48`, `:174-215` |
| Overflow non défini | **Corrigé** : `checkedAdd`/`checkedProduct`, taxe sans overflow, `static_assert(taxPercent == 20)` | `Metering.cpp:28-40`, `:395-397`, `:414-433` |
| Période à cheval ignorée | **Corrigé** : refus explicite (`ValidationException`), période bornée à 366 j | `Metering.cpp:136-145`, `:305-308`, `:406` |
| Invariant `amount = quantity × unitPrice` | **Respecté** : lignes par gabarit et par palier, répartition déterministe du reste | `Metering.cpp:347-394` |
| Recalcul tautologique | **Corrigé** : formule de référence (tout au tarif haut moins remise de palier), sans `invoice()` | `Metering.cpp:404-436` |
| Pas de registre de migration | **Toujours absent** : schéma inline `IF NOT EXISTS`, pas de checksum | `Metering.cpp:40-60` |
| `billing_001.sql` mort | **Toujours non utilisé et désormais divergence** : il ne contient pas `usage_keys` ni le schéma courant | `database/schema/billing_001.sql` vs `Metering.cpp:47-48` |
| Tarifs figés (20 %) | **Toujours figé**, documenté comme limite | `Metering.hpp:68-78`, `docs/BILLING.md` |
| Raccordement F3/API | **Corrigé** : `BillingEngine` construit dans `nimbus-api/src/main.cpp`, quotas et mesures utilisés par `RealCloudEngine` | `main.cpp:223-228`, `RealCloudEngine.cpp:432`, `:460-494`, `:573` |
| Couverture tests | **Étendue** : 10 cas dont overflow cumulé, bornes de paliers/arrondi, corruption de quota, dédup durable, regroupement par gabarit | `nimbus-core/tests/test_billing.cpp:15-305` |

**Conclusion de l'addendum** : sur le périmètre demandé (`8d670be`), `feat/billing` apportait de meilleures garanties de base ; sur l'état courant, l'implémentation de Nel est plus correcte sur la facture, déjà raccordée, testée et compilée sans avertissement. La recommandation unique est donc de **conserver Nel comme base** et de n'en porter que les garanties manquantes (§7.2).
