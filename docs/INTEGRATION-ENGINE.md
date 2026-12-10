# Intégration de la PR moteur

Source : `origin/main`, commit de fusion
`1e555e98648ddb5e5669c4af78e086a9db3f0481`.
Branche cible : `feat/security-console`, jamais une fusion vers `main`.
Point sauvegardé avant intégration :
`8fb95f517289db1ba0dd1c8cfead9645c1bfdca3`, déjà publié.

## Réconciliation

La fusion Git (`--no-ff`) a réussi sans conflit textuel. Le fichier commun
`nimbus-core/CMakeLists.txt` conserve :

- les sous-répertoires et bibliothèques F1/F2/F3/F4/F11 de Steve ;
- les sources IAM et audit, OpenSSL et les tests F5/F9 de Nel ;
- les tests et composants API, console et simulateur.

Aucun module ni test n'est supprimé. Les contrats restent inchangés.
La première compilation vierge sous GCC/Qt Linux a néanmoins détecté des
conversions ambiguës `std::int64_t`/`Tick` vers `QVariant` dans `ResourceStore`.
La correction d'intégration utilise explicitement `qlonglong`, sans conversion
flottante ni changement de logique métier. Le test F1 ajouté vérifie des
capacités et timestamps/historique impairs supérieurs à 2^53.

## Preuves obtenues

Compilations depuis dossiers vierges Debug et ASan avec `-Werror`, sans
avertissement. CTest complet : **26/26 Debug**, **26/26 ASan**, sorties 0.
`hotes --scene all --seed 20261209` : quatre scènes, **98 contrôles**, zéro
échec, en Debug et ASan. Un second transcript Debug de même graine est identique.
Commandes exactes et logs : `PROGRESS-NEL.md`.

Ces scènes utilisent les vrais composants du moteur, pas `FakeCloudEngine`.
Elles ne démontrent pas encore un parcours via IAM/API/console, ni la
facturation F10 : la scène 2 utilise son budget local de démonstration.
Le cahier des charges exige **sept scènes**, à distinguer des propriétés de
sécurité S1 à S10.

## Raccordement applicatif du 10/12/2026

Les preuves ci-dessus restent celles de la fusion historique. Le nouveau
`nimbus-api/{include/nimbus/api,src}/RealCloudEngine.*` relie maintenant
ResourceStore, CIDR/IPAM, WeightedScore/Scheduler, DeploymentController et la
flotte simulée de `hotes`. L'hôte autonome injecte cet adaptateur, IAM, F9,
Meter/BillingEngine, SecretStore et PrivilegeAnalyzer réels. Aucun moteur factice
n'est injecté dans le serveur de démonstration.

La console existante lit `/snapshot` par `IApiClient`, hors thread GUI. Aucun
accès SQLite ni nouvelle direction visuelle : ressources filtrées par IAM,
nettoyage des données à la déconnexion et erreurs non remplacées par des fixtures.

### Parcours et permissions

Toutes les routes nécessitent une session issue de la signature TCP ; aucun
paramètre locataire n'est accepté.

| Parcours | Routes principales | Action IAM |
|---|---|---|
| Ressources | GET/POST `/resources`, GET `/resources/:id`, POST `/resources/:id/desired` | `nimbus:resource:read/create/update` |
| Réseau | POST `/networks/:id/configure`, `/allocate` | `nimbus:resource:update`, aussi sur le propriétaire de l'adresse |
| Déploiement | GET `/deployments/:id`, POST `/revision`, `/load`, `/health` sous ce chemin | `nimbus:resource:read/update` |
| Analyse et politiques | GET `/privileges`, POST `/privileges/simulate`, `/policies/validate`, `/policies` | `nimbus:iam:analyze`, `nimbus:iam:policy:write` |
| Coffre | GET/POST `/secrets`, GET `/secrets/:id`, `/versions`, POST `/rotate` | `nimbus:secret:read/write` |
| Facture | GET `/billing/invoice`, `/billing/recompute`, `/billing/invoice.pdf` | `nimbus:billing:read` |
| Simulation | POST `/simulation/advance`, `/simulation/inject` | `nimbus:simulation:inject` **et** acteur opérateur configuré localement |

Les sous-chemins déploiement/coffre incluent leur identifiant. Chaque nouvelle
mutation exige `idempotencyKey` non nul identique dans les paramètres et
l'enveloppe. Les lectures de facture exigent `from`/`to` en ticks simulés.
Le changement désiré prend `desired` entier 1–4. Les champs inconnus et valeurs
hors bornes sont refusés. Les opérations de simulation globale ne sont jamais
un droit implicite de locataire.

L'admission F10 utilise consommation cumulative, comptes VM/réseaux et dépense
mesurée, y compris les réplicas et le surplus de rollout. Les bornes IAM d'un
déploiement sont vérifiées sur capacité unitaire × (`max` + `batchSize`).
La mesure porte sur les secondes simulées écoulées, avec reste CPU conservé et
clé durable d'intervalle ; aucun trafic ni minute d'usage ne sont inventés.
  Le stockage existant reste mesuré à l'arrêt. Les périodes de facture coupant
un intervalle sont refusées, pas silencieusement sous-facturées.
La résolution est la seconde entière : la queue sub-seconde d'un intervalle
clos lors d'une transition est tronquée ; le reste en milli-CPU-secondes est
conservé. Ce n'est pas une mesure à la milliseconde.

### Démonstration persistante

`python3 scripts/run-preview.py` crée/conserve un profil privé 0700/0600, trois
clés indépendantes externes au dépôt, un réseau et deux VM fictives. La variable
locale explicite `NIMBUS_DEMO=1` autorise le provisionnement de la politique
de démonstration et désigne son acteur comme opérateur de simulation.
Les politiques préexistantes ne sont pas supprimées ; les refus restent
prioritaires. Ce profil n'est pas un compte de production.

L'hôte nécessite `NIMBUS_STATE_DIR`, `NIMBUS_KEY_FILE`,
`NIMBUS_AUDIT_KEY_FILE`, `NIMBUS_VAULT_KEY_FILE`. Ne jamais recréer une clé
de coffre manquante si `secrets.sqlite` existe : restaurer la clé originale.
Les horloges de sécurité (murale, anti-rejeu) et moteur (simulée, persistée)
sont distinctes. La simulation évolue par ticks explicites, pas en autonomie
murale. Les vraies erreurs moteur/stockage/audit peuvent toujours produire 503.

### Cohérence et limites

- Les contrats partagés et fichiers métier de Steve ne sont pas modifiés.
- API : état 0 réservé avant intention/effet, laissé en quarantaine si résultat
  incertain ; état 2 conserve réponse expurgée et preuve pour relivraison
  d'audit, sans répéter l'effet ; état 1 terminé. Un retry réévalue IAM et
  lie acteur, méthode et chemin exacts. Une erreur ne signifie jamais rollback.
- Pas de transaction distribuée moteur/IAM/coffre/compteur/API/audit.
  La clé d'intervalle F10 évite un doublon du même intervalle, pas toute forme
  d'incertitude entre bases : un même début d'intervalle avec une fin différente
  est refusé en conflit et nécessite réconciliation manuelle, sans nouvelle
  charge. Les livraisons d'audit peuvent être dupliquées.
- Les mutations de secrets utilisent des clés à usage unique : replay terminé
  refusé (409), reprise de livraison d'état 2 sans nouvel effet. Aucune valeur
  ni empreinte de valeur secrète dans le cache API ; les lectures autorisées
  renvoient le clair seulement au demandeur.
- Les contrôleurs F4 ne disposent pas de restauration de leur état interne :
  après redémarrage leurs commandes refusent explicitement
  `PreconditionFailed`. Les ressources/placements/temps restent persistants.
  Une reprise complète des contrôleurs exige coordination avec Steve.
  La persistance F1 ne distingue pas non plus les causes superposées de panne
  hôte/zone ; leur restitution indépendante après reprise n'est pas garantie.
- Admission refusée à la borne de 1000 ressources par locataire ; facturation
  refusée au-delà de 10000 mesures pour la période. Intervalle de mesure maximal
  un jour, période de facture maximale 366 jours ; dépense d'admission annuelle.
- Les scènes TCP ne remplacent pas les sept scènes intégrales du PDF.
  CRUD des règles stateful, appairage, toutes les contraintes interactives du jury,
  reprise automatique des contrôleurs et diagnostic TCP d'une chaîne déjà
  corrompue ne sont pas attestés par cette intégration. Les contrôles dédiés de
  `hotes` restent une preuve distincte des composants moteur.

Commandes, résultats et limites de validation du lot : dernière section de
`PROGRESS-NEL.md`. F12 complet/design, Windows et TSan ne sont pas validés ici.
