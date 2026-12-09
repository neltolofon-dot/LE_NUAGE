# Audit et détection — F9

Ce document décrit le périmètre du lot F9. Les preuves de livraison et commandes
effectivement exécutées sont consignées dans `PROGRESS-NEL.md`.

## Propriété et confiance

Le journal réel implémente `IAuditLog` dans `nimbus::core::audit::AuditLog`.
Sa connexion QtSql `audit.sqlite` appartient au thread créateur. L'API utilise
la même boucle propriétaire pour ses services ; aucun accès SQLite depuis le
fil graphique n'est autorisé.

La clé HMAC d'audit est externe au journal, générée par une source
cryptographique et différente de la clé de signature des comptes API.
Elle ne doit jamais figurer dans un commit, une réponse ou un événement.
Une clé incorrecte et une chaîne altérée ne doivent pas déclencher de
réinitialisation silencieuse.

## Chaînage et preuve

Chaque événement conserve qui, quoi, origine, date, résultat et politique
appliquée lorsqu'elle est connue. Les échecs d'authentification peuvent ne pas
avoir d'identité vérifiée ; aucune identité client n'est inventée dans ce cas.
Un identifiant de corrélation public relie la réponse API aux événements.

Les champs sont encodés de façon déterministe et non ambiguë avant HMAC-SHA256.
Le journal attribue séquence, hash précédent et hash courant ; les valeurs
fournies par un appelant ne constituent pas une preuve.
La tête authentifiée utilise un domaine cryptographique distinct et est mise
à jour dans la transaction SQLite de l'ajout.

La vérification doit localiser le premier lien modifié ou manquant, y compris
une suppression en fin de journal. Un journal détecté comme altéré refuse de
poursuivre les ajouts : aucune réparation ni destruction automatique.
La séquence reflète l'ordre des ajouts ; la date reflète l'occurrence d'origine.
Une preuve différée peut donc avoir une date antérieure à celle du dernier
ajout, sans rompre la chaîne. Les dates négatives ou futures restent rejetées.

**Limite fondamentale :** restaurer une ancienne copie complète et
cryptographiquement valide du journal et de sa tête ne peut être détecté sans
ancre de fraîcheur indépendante. La clé externe empêche la falsification de
nouveaux liens, mais ne prouve pas à elle seule que la copie est la plus récente.
Le journal n'est pas présenté comme immuable face à un administrateur maîtrisant
simultanément stockage, clé et sauvegardes.
L'absence complète d'un fichier ne prouve pas qu'il n'a jamais existé : un
provisionnement sur un chemin neuf relève du code local de confiance. Dans un
fichier existant, l'absence des tables/tête attendues doit au contraire être
refusée, pas traitée comme un nouveau journal.

## Détection

Les règles utilisent l'horloge injectée et des fenêtres bornées : rafales,
énumération de ressources inexistantes, refus répétés, origines inhabituelles
et rejeu. Les compteurs locataire/origine ne doivent pas être contournables en
répartissant les appels entre plusieurs comptes du même locataire. Les alertes
sont filtrées par locataire et sont des indications
de règles déterministes, pas la preuve d'une intrusion réelle.
Les seuils et limites configurés doivent être fournis avec les résultats des
tests. Ne pas supprimer un journal complet pour faire de la place : la
saturation refuse de nouvelles opérations jusqu'à une action explicite.

## Export et API

Un export CSV reste filtré par locataire et borné. Les cellules textuelles sont
protégées contre l'évaluation comme formules, y compris après espaces ou
caractères de contrôle ; guillemets et retours à la ligne sont échappés selon
les règles CSV. Ne pas confondre échappement CSV et protection contre les formules.
La limite de lignes ne suffit pas : les octets sérialisés doivent également être
bornés, y compris après expansion CSV puis JSON.

Les routes d'audit exigent une session authentifiée et la permission
`nimbus:audit:read`. Le locataire provient exclusivement du contexte vérifié.
La vérification globale de chaîne est une opération interne/locale : ne pas
divulguer aux locataires la position d'une entrée appartenant à un autre.

## Cohérence et confidentialité

Le message signé peut contenir un jeton. Le journal ne conserve ni sa valeur,
ni le hash du message brut qui le contient. La projection auditée est expurgée
avant toute empreinte. Les identifiants de corrélation ne sont pas des credentials.

Intention, effet métier et confirmation d'audit ne partagent pas une transaction
distribuée. Le résultat de création et son événement de fin à livrer sont
persistés dans la base API ; une reprise livre cette même preuve sans rappeler
le moteur. La date, l'acteur, l'origine et la politique de cette preuve restent
ceux de l'appel original ; l'autorisation d'une nouvelle tentative est vérifiée
séparément. Une livraison peut être répétée après crash : aucune garantie
d'exactement une livraison n'est annoncée. Une réservation d'effet incertain
reste bloquée. Voir `INTEGRATION-SECURITY.md`.

Le moteur de Steve n'est pas implémenté par ce lot. Les tests d'intégration
utilisent des doubles explicitement identifiés pour cette frontière uniquement.
