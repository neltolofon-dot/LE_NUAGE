# Coffre de secrets — F8

Implémentation : `nimbus-core/include/nimbus/core/secretvault/SecretVault.hpp`,
`src/secretvault/SecretVault.cpp`, `database/schema/secrets_001.sql`, tests
`core.secrets`. Les contrats `Secrets.hpp` restent inchangés.

## Modèle de confidentialité

Chaque locataire possède une clé de données aléatoire distincte, générée par
OpenSSL CSPRNG et enveloppée par une clé maîtresse externe fournie au
constructeur. La clé maîtresse n'est jamais persistée dans `secrets.sqlite`,
ni affichée dans une erreur, un journal ou un profil graphique. Son buffer est
nettoyé à la destruction.

Les valeurs sont chiffrées en AES-256-GCM avec des nonces CSPRNG de 96 bits.
Les données associées authentifiées lient le locataire, l'identifiant et la
version : un déplacement de ciphertext entre locataires, versions ou secrets
est détecté par échec de vérification du tag. Seuls nonce, ciphertext et tag
sont stockés (encodés base64) ; ni clair, ni empreinte de la valeur du secret.

## Contrôles d'accès

Toutes les opérations utilisent un `AuthContext` issu de
`IamService::contextForToken` : la capacité locale prouve la possession du
jeton. Les identifiants, le locataire, le MFA et le rôle déclarés par un
client ne sont jamais adoptés. Les actions exigées sont
`nimbus:secret:write` (création/rotation) et `nimbus:secret:read` (lecture,
liste, versions), avec refus implicite et refus explicite prioritaires.

La vérification de propriété du locataire précède l'autorisation fine pour
`get`/`versions` : un secret absent et un secret d'un autre locataire
renvoient le même `NotFound`, sans indice d'existence. Une autorisation
accordée ne remplace jamais cette isolation.

## Versions et journal

`put` crée la version 1 active. `rotate` chiffre à nouveau la valeur lue, crée
une version active supplémentaire et conserve les anciennes versions
déchiffrables avec leur AAD d'origine. Le changement d'état et la nouvelle
version sont dans une transaction SQLite locale. Les versions sont bornées à
200 lignes affichables et 1 000 000 de versions.

Un sink `IAuditLog` peut être injecté via `setAuditSink`. Les événements
contiennent acteur, locataire, méthode, route sans valeur et corrélation
publique aléatoire ; aucun secret ni empreinte brute de sa valeur. Un échec de
livraison d'audit sur une opération réussie fait échouer l'appel (`503`
applicable) plutôt que de le présenter comme entièrement audité. Le sink est
optionnel au niveau bibliothèque ; l'hôte applicatif fournit le journal réel F9.

L'intégration du 10/12 expose les routes TCP `/secrets` sous IAM avec clé
maîtresse externe indépendante. Métadonnées filtrées individuellement, clair
uniquement dans la réponse de lecture autorisée, mutations à clés d'usage
unique sans empreinte de valeur dans le cache API. Une erreur d'audit ne
garantit aucun rollback ; voir `INTEGRATION-ENGINE.md`.

Limites : pas d'option d'effacement de version. Aucune valeur secrète réelle n'est utilisée dans
les fixtures : seules des chaînes de test publiques sont chiffrées. L'usage
d'`ISecretEnvelope::encrypt/decrypt` direct suppose un identifiant factice ;
le coffre utilise directement `sealWith`/`openWith` avec les vrais AAD.
