# Captures de livraison — Nimbus

Captures **authentiques** produites par `QWidget::grab()` (plateforme Qt
`offscreen`) pendant le test `console.workflows` de la branche
`fix/final-delivery`, en résolution 1366×768 (les variantes 1280×720 et
1920×1080 sont régénérées au même endroit par le test). Données de fixture
pédagogiques locales uniquement : aucun secret, jeton ou clé n’apparaît —
le champ de secret de la page de connexion est masqué.

| Fichier | Écran |
|---|---|
| `login-1366x768.png` | Connexion |
| `overview-1366x768.png` | Vue d’ensemble |
| `dashboard-1366x768.png` | Tableau de bord |
| `resources-1366x768.png` | Ressources (tableau) |
| `dialog-create-resource.png` | Dialogue de création de ressource |
| `topology-1366x768.png` | Topologie réseau et flux évalués |
| `identity-1366x768.png` | Identités et accès |
| `policies-1366x768.png` | Politiques IAM / simulateur |
| `security-1366x768.png` | Centre de sécurité / audit |
| `secrets-1366x768.png` | Coffre de secrets |
| `dialog-create-secret.png` | Dialogue de création de secret (valeur jamais affichée) |
| `billing-1366x768.png` | Facturation |
| `lab-1366x768.png` | Laboratoire — parcours de soutenance |
| `laboratoire-resultat.png` | Résultat d’une scène exécutée au Laboratoire |
| `settings-1366x768.png` | Paramètres |

Pour régénérer :

```sh
cmake --build build-delivery-debug -j2
QT_QPA_PLATFORM=offscreen ctest --test-dir build-delivery-debug -R console.workflows
# captures dans /tmp/opencode/f12-captures/ (1366×768 copiées ici pour la livraison)
```

L’exemple de facture PDF est rendu par le moteur de facturation réel
(`Metering::renderPdf`, vérifié par `core.billing`) sur une facture de
démonstration (total 396, même fixture que le test). Conformément à la
politique du dépôt (`.gitignore` : `*.pdf`), ce PDF n’est pas versionné : il
est joint à l’archive locale de livraison. L’export interactif se fait
depuis la page Facturation de la console.
