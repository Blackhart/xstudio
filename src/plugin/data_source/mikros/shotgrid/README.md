# Mikros ShotGrid sign-in

Menu **ShotGrid → Connexion** in the xSTUDIO menu bar. It is a separate plugin
from the Shot Browser. There is no panel.

There is no script account. **ShotGrid → Connexion** opens the Autodesk page
for the site in `SHOTGRID_URL`. Email, Active Directory password, and MFA
happen on that page. When the page reaches `/auth/landing`, the `_session_id`
cookie is exchanged for a REST token. That token is what every Mikros plugin
sharing the pms session calls with. **Connexion** is then greyed, and
**ShotGrid → Déconnexion** becomes available. **Déconnexion** forgets the
refresh token and the session id. Until the next **Connexion**, reads fail
with `shotgrid: not signed in`.

No password is stored. The refresh token and the session id are written to the
plugin preferences so the next launch stays signed in without the Autodesk
page. The refresh token is single-use and is rewritten each time ShotGrid
issues a new one. If it has expired, the saved session id is tried next. The
page is shown again only when both are rejected.

`MIKROS_PMS_BACKEND=fake` has no ShotGrid session. The dialog then reports that
user sign-in is not available.

The plugin is compiled only when Qt 6 WebEngineWidgets is part of the Qt
build used by xSTUDIO. Without that module the rest of the build still
configures, and the ShotGrid menu is absent.
