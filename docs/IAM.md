# IAM — F5

Implémentation locale : `nimbus-core/include/nimbus/core/iam/` et
`nimbus-core/src/iam/`. Les tests métier sont les trois exécutables
`test-core-iam_policy`, `test-core-iam_persistence`, `test-core-iam_sessions`.
Les résultats de livraison sont consignés dans `PROGRESS-NEL.md`.

## Frontières de confiance

`IamService` est la façade applicative. `IamStore` et `PolicyEngine` sont des
composants internes ; les exposer directement comme routes réseau contournerait
les vérifications de possession du jeton.

Le provisionnement local crée utilisateurs, groupes, rôles, associations et
politiques initiales. `issueSession(actor, mfaVerified, duration)` fait partie
de ce provisionnement de confiance : ce n'est pas une méthode de connexion
utilisateur. Appeler `sealBootstrap()` avant d'accepter des clients.

`contextForToken()` vérifie le jeton et produit une capacité locale dans
`AuthContext::requestNonce`. Les appels authentifiés relisent la session,
l'utilisateur et l'éventuelle délégation. Modifier les champs tenant, acteur,
MFA ou rôle d'un contexte ne doit jamais étendre ses droits.

Les capacités sont locales à une instance du service, bornées à 4096 sessions
actives. Résoudre plusieurs fois le même jeton réutilise sa capacité ; les
entrées expirées/révoquées sont purgées périodiquement. Une éviction LRU invalide
définitivement l'ancien contexte ; une nouvelle preuve du jeton permet d'obtenir
une nouvelle capacité, sans réactiver l'ancien contexte. Ne pas confondre cette
capacité avec le nonce anti-rejeu du protocole TCP.

L'origine provient du transport de confiance, pas d'un champ JSON client.
Les identifiants de ressource, étiquettes et capacités utilisés pour autoriser
une mutation doivent venir d'une lecture métier filtrée par locataire :
l'IAM seul ne connaît pas la propriété des ressources du moteur de Steve.

## Politiques et plafonds

Ordre invariant : tout refus explicite correspondant, y compris conditionnel,
prime sur toute autorisation ; sinon une autorisation explicite est nécessaire.
Les plafonds utilisateur/rôle restreignent les droits, sans en accorder.

Les motifs d'action et de ressource sont exacts ou à un seul joker final
contrôlé. Les actions inconnues sont rejetées. Les conditions concernent
l'origine IPv4/CIDR, les ticks de simulation, les étiquettes et la MFA.
Les simulateurs produisent des réponses hypothétiques, pas des credentials.

L'argent reste entier. Un plafond financier non nul est conservateur :
en l'absence d'entrée de dépense fiable dans les contrats actuels, l'opération
est refusée plutôt qu'autorisée en ignorant ce plafond. Le contrôle financier
réel relève de l'intégration F10.

## Persistance et exécution

Base dédiée `iam.sqlite`, connexion QtSql confinée au thread appelant.
Requêtes préparées, contrôles de locataire sur les associations, empreintes de
jetons en base ; les jetons opaques sont produits par OpenSSL CSPRNG.
Le clair n'est remis qu'à l'émission, pas dans les journaux.

Les anciens schémas IAM expérimentaux incompatibles doivent provoquer une
erreur explicite ; aucune migration destructive automatique n'est autorisée.
Les migrations du moteur cloud restent sous la responsabilité de Steve.

## Limites avant F7

L'émission après authentification passe par une méthode privée accessible
uniquement au pont interne `nimbus::api::SessionIssuer`. Celui-ci doit vérifier
la signature et l'association clé/compte de confiance avant de l'appeler.
Cette émission fonctionne après fermeture du provisionnement ; elle dérive
l'identité de SQLite et force MFA à faux : une signature HMAC seule n'est pas
une authentification renforcée.

F7 réseau est en cours de livraison ; l'audit chaîné relève de F9. Ne jamais
exposer les paramètres de provisionnement comme identité authentifiée.
Ne pas revendiquer S1, S3 de bout en bout ou S10 sur la seule base des tests IAM.
