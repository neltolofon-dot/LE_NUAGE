# Guide de démonstration des scènes 1 à 4

> **État historique — contribution Steve.** Les résultats et limites de ce document décrivent la branche Windows avant intégration. Pour l'état courant de Nimbus (sept parcours intégrés, validation et blocage S10), consulter la [validation finale](../FINAL-VALIDATION.md) et [la démonstration intégrée](../DEMONSTRATION.md). Les tests Windows de cette version fusionnée restent à rejouer.

La démonstration s'appuie sur l'exécutable `hotes`, qui lance les **vrais**
composants F1–F4/F11 contre une infrastructure simulée. Chaque scène est
auto-vérifiée : elle produit un transcript, des décisions expliquées et une liste
de contrôles avec un bilan.

> Les scènes 5 à 10 ne sont pas implémentées. Ne pas les annoncer ni tenter de
> les lancer : `hotes` refuserait `--scene 5` avec le code 2.

## 1. Préparation

### Windows (vérifié)

```powershell
$env:PATH = 'C:\Qt\6.12.1\mingw_64\bin;C:\Qt\Tools\mingw1510_64\bin;' +
            'C:\Qt\Tools\mingw1510_64\opt\bin;' + $env:PATH

# si le build n'existe pas encore
cmake --preset windows-debug
cmake --build --preset windows-debug -j 8
```

L'exécutable est à la racine : `.\build-windows-debug\hotes.exe`.

### Linux

```bash
cmake --preset debug
cmake --build --preset debug -j
# binaire attendu : build-debug/hotes/hotes
```

### Vérification rapide

```powershell
.\build-windows-debug\hotes.exe --liste
```

Sortie attendue :

```text
1  region  Scène 1 — L'ouverture de la région
2  clients Scène 2 — Les premiers clients
3  failure Scène 3 — La panne
4  load    Scène 4 — Le pic de charge
```

## 2. Déroulé recommandé (20 minutes)

| Temps | Action | Message à faire passer |
|---|---|---|
| 2 min | `hotes --scene 1` | isolation locataire, CIDR, IPAM, groupes |
| 4 min | `hotes --scene 2` | placement expliqué, anti-affinité, quota, capacité |
| 5 min | `hotes --scene 3` | panne, priorité, réparation, désiré conservé |
| 5 min | `hotes --scene 4` | hystérésis, rollback automatique |
| 2 min | rejeu même graine | déterminisme |
| 2 min | entrées invalides | refus explicites, code 2 |

Une exécution complète :

```powershell
.\build-windows-debug\hotes.exe --scene all --seed 20261209
```

Résultat vérifié sur cette branche :

```text
Scène 1 — 34/34 contrôles, 0 échec
Scène 2 — 27/27 contrôles, 0 échec
Scène 3 — 23/23 contrôles, 0 échec
Scène 4 — 14/14 contrôles, 0 échec
hotes: toutes les scènes exécutées avec succès (graine 20261209).
```

Code de sortie : **0**. Un seul contrôle en échec donnerait le code **1** et un
message explicite.

## 3. Scène 1 — L'ouverture de la région

```powershell
.\build-windows-debug\hotes.exe --scene 1 --seed 20261209
```

Ce qui est réellement exécuté :

1. ouverture d'une base SQLite temporaire via `EngineDatabase` ;
2. enregistrement de deux locataires et de deux projets ;
3. refus d'un CIDR `10.10.0.0/33` (préfixe hors `0..32`) ;
4. refus d'un bloc `10.10.0.128/25` qui chevauche `10.10.0.0/24` ;
5. création de deux réseaux disjoints et de quatre machines ;
6. allocation d'adresses uniques, hors réseau/diffusion/passerelle ;
7. lecture d'une machine Alpha par Beta → `NotFound`, sans fuite d'existence ;
8. allocation dans le réseau étranger → `NotFound` ;
9. listes filtrées par locataire ;
10. groupe `sg-web` : SSH limité au sous-réseau, HTTPS public, réponse sortante
    autorisée seulement après établissement d'une connexion stateful.

À montrer : les lignes `[OK]` et les décisions en français. À dire : la base est
réelle, mais temporaire ; la topologie n'est pas encore affichée dans la console
graphique.

## 4. Scène 2 — Les premiers clients

```powershell
.\build-windows-debug\hotes.exe --scene 2 --seed 20261209
```

Ce qui est réellement exécuté :

- flotte simulée : 3 hôtes Alpha, 2 hôtes B, capacité `4000 mCPU / 8192 MiB /
  20480 MiB` chacun ;
- **Alpha** : 3 réplicas `vm-small` avec anti-affinité, placés sur 3 hôtes
  distincts ;
- **Beta** : 2 réplicas `vm-large` acceptés, le troisième refusé par le budget
  (`HardLimit`) ;
- **Gamma** : une demande `8000 mCPU / 16384 MiB / 40000 MiB` refusée faute de
  capacité, avec motif ;
- vérification finale : aucune surallocation sur aucun hôte.

La stratégie utilisée est `weighted-score` ; chaque décision affiche le score et
l'hôte retenu. Le quota est fourni par `LocalQuota`, un stand-in local explicite :
la facturation réelle n'est **pas** branchée dans cette scène.

## 5. Scène 3 — La panne

```powershell
.\build-windows-debug\hotes.exe --scene 3 --seed 20261209
```

Ce qui est réellement exécuté :

1. 6 hôtes sur 2 zones, 8 machines : `api-1..4` priorité 10, `batch-1..4`
   priorité 1 ;
2. `ChaosGenerator` produit un calendrier déterministe avec **1 panne d'hôte**,
   **1 panne de zone**, 2 dégradations de lien et 2 pics de charge ;
3. les machines des hôtes/ zones tombés sont retirées et mises en `pending` ;
4. `Scheduler::replan` replace par priorité décroissante ;
5. les services critiques passent avant les traitements de fond ; une priorité
   basse peut être refusée si la capacité manque ;
6. aucun placement ne subsiste sur une zone morte ;
7. après `host.recovered` / `zone.recovered`, les 8 machines sont replacées ;
8. l'état final est « 8 machines saines réparties sur les deux zones ».

À montrer : `deployment.degraded`, `repair.placed`, `repair.refused`,
`deployment.repaired`, et la ligne « désiré=8, placé=…, en attente=… ».

## 6. Scène 4 — Le pic de charge

```powershell
.\build-windows-debug\hotes.exe --scene 4 --seed 20261209
```

Ce qui est réellement exécuté :

| Tick | Charge | Attendu |
|---|---|---|
| initial | — | v1 convergée, 2 instances saines |
| 60 000 | 60 % | bande morte, aucune action |
| 130 000 | 90 % | montée 2 → 3 |
| 150 000 | 95 % | refroidissement, pas de seconde montée |
| 200 000 | 25 % | descente 3 → 2 après refroidissement |
| 205 000 | 50 % | aucune oscillation |
| 210 000 | — | rollout v2, première vague créée |
| 211 000 | — | réplica v2 malsain → rollback vers v1 |
| final | — | convergé, 2 saines, `rollbacks = 1` |

Le rollback est déclenché par la **santé** du nouveau réplica, pas par une
commande manuelle. Les événements `deployment.rollout.failed` et
`deployment.rollback.completed` sont publiés une fois chacun.

## 7. Prouver le déterminisme

```powershell
.\build-windows-debug\hotes.exe --scene all --seed 20261209 | Out-File run1.txt
.\build-windows-debug\hotes.exe --scene all --seed 20261209 | Out-File run2.txt
Compare-Object (Get-Content run1.txt) (Get-Content run2.txt)   # aucun écart

.\build-windows-debug\hotes.exe --scene all --seed 7 | Out-File run7.txt
Compare-Object (Get-Content run1.txt) (Get-Content run7.txt)   # écarts attendus
```

Sous Linux, remplacer `Out-File` par `>`, et `Compare-Object` par `diff -u`.

Le test `hotes.scenes` vérifie la même propriété sans passer par le texte :
deux exécutions de même graine ont la même empreinte 64 bits
(`SceneReport::fingerprint`), une graine différente change l'empreinte.

## 8. Prouver les refus

```powershell
.\build-windows-debug\hotes.exe --scene 5       # code 2, "scène inconnue: 5"
.\build-windows-debug\hotes.exe --seed abc      # code 2, "graine invalide: abc"
.\build-windows-debug\hotes.exe --wat           # code 2, "argument inconnu: --wat"
.\build-windows-debug\hotes.exe --scene         # code 2, "valeur manquante"
.\build-windows-debug\hotes.exe --help          # code 0
```

Aucune valeur n'est interprétée silencieusement : une scène inconnue ou une
graine non numérique ne retombe pas sur une valeur par défaut.

## 9. Questions à anticiper pendant la démo

- **« La console montre-t-elle ces scènes ? »** Non. `hotes` est un exécutable
  de simulation auto-vérifié ; le raccordement à l'API et à la console n'est pas
  réalisé dans cette branche.
- **« Où sont les preuves ? »** Dans le transcript de `hotes` et dans
  `ctest` (`hotes.scenes`) ; les scènes échouent avec le code 1 si un contrôle
  casse.
- **« Pourquoi une base temporaire ? »** Pour que la démonstration soit
  reproductible et sans état résiduel. La persistance réelle est testée par
  `f1.store` et par les redémarrages d'API décrits dans
  [07-tests-limitations.md](07-tests-limitations.md).
- **« Où sont les scènes 5 à 10 ? »** Non implémentées ; le cahier des charges
  les décrit, mais aucun code ni test ne les couvre à ce commit.

## 10. Dépannage rapide

| Symptôme | Cause | Correctif |
|---|---|---|
| `0xC0000135` au lancement Windows | DLL Qt/OpenSSL absentes du `PATH` | ajouter `Qt\6.12.1\mingw_64\bin` et `Qt\Tools\mingw1510_64\opt\bin` |
| `hotes` introuvable | mauvais dossier | Windows : racine du build ; Linux : `build-debug/hotes/hotes` |
| Scène 3 sans panne | graine inattendue | utiliser `--seed 20261209`, ou vérifier la ligne « panne d'hôte planifiée » |
| Rollback absent scène 4 | binaire obsolète | reconstruire avec le preset courant |
