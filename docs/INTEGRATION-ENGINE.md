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

## Suite

Une fusion de sources ne branche pas automatiquement `ICloudEngine` sur
`ResourceStore`, les contrôleurs et les snapshots. Cet adaptateur et les quotas
transactionnels restent à coordonner ; ne pas annoncer des ressources visibles
dans la console sur la seule base du merge.

Après validation et publication de l'intégration, reprendre F8 : coffre de
secrets par locataire, chiffrement AES-256-GCM avec enveloppe, versions et
rotation, politiques IAM et lectures auditées sans valeur ni empreinte du secret.
