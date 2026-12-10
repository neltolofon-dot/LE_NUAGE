# Chacal — scénarios hostiles locaux

Implémentation : `chacal/include/nimbus/chacal/Scenarios.hpp`,
`src/Scenarios.cpp`, `src/main.cpp`, tests `chacal.scenarios`.
Chaque requête passe par `IApiClient`/`TcpApiClient` vers `127.0.0.1` ; aucun
accès direct à SQLite, au moteur ou à IAM. Le générateur ne vise aucune cible
externe et n'est pas un outil d'attaque réel.

## Scénarios disponibles

| Nom | Contrôle attendu |
|---|---|
| `auth` | signature valide acceptée ; signature falsifiée, rejeu de nonce et horodatage hors fenêtre refusés |
| `isolation` | énumération d'identifiants inexistants/étrangers : réponses uniformes, aucune fuite d'existence |
| `malformed` | champ inconnu et corps démesuré refusés proprement |
| `rate` | rafale de requêtes signées ; limitation par locataire vérifiée |
| `all` | ensemble des précédents, y compris une connexion de préparation |

Le transcript JSON imprime scenario, libellé, statut, code stable, `requestId`
et caractère attendu. Il ne contient ni secret de signature, ni jeton de session,
ni corps de requête. Les nonces sont dérivés d'un générateur déterministe de
graine configurable, mais les jetons et clés restent externes.

## Lancement

```sh
./build-debug/chacal/chacal --profile /chemin/privile/key.json --port 4545 \
    --scenario all --seed 20261209
```

Le profil doit contenir `keyId` et `secretHex` (32 octets en hexadécimal), sous
droits 0600, ou les valeurs peuvent venir de `NIMBUS_CHACAL_KEY_ID` et
`NIMBUS_CHACAL_SECRET_HEX`. Un code de sortie 1 signale qu'une requête hostile
attendue comme refusée a été acceptée ; 2 indique une configuration invalide.

## Preuve et limites

Validation locale réelle : serveur autonome démarré sur TCP localhost avec le
journal F9 réel, exécution `all` : 31 tentatives, réparties en 4 authentification,
13 isolation, 2 malformées et 12 débit ; aucune requête hostile acceptée.
Les réponses observées sont principalement 401 pour les refus d'authentification,
400 pour les entrées invalides et 503 pour les routes de ressources sans moteur.
Les identifiants de corrélation sont présents sur les réponses protocolaires ;
une trame rejetée au cadrage peut n'avoir aucun `requestId`.

Limites : cette version ne rejoue pas les scènes 1 à 4 du moteur (celles-ci
restent exécutables via `hotes`) et n'exerce pas encore les routes de secrets
ou de facturation, absent de l'API. Les codes d'erreur sont uniformisés sur le
fil : un rejeu et une signature fausse donnent le même statut public 401, tout
en restant distinguables dans le journal interne.
*** End Patch
