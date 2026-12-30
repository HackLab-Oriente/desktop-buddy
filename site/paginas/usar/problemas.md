# Cuando algo no va

| Lo que ves | Qué significa | Qué hacer |
|---|---|---|
| Un código QR | No tiene red guardada, o la última que pusiste no conectó | [Conéctalo al WiFi](wifi.md) |
| Escaneaste el QR y no se abre la página | El teléfono no detectó el portal. Pasa en algunos Android | Abre `http://192.168.4.1/setup` |
| «Todavía no tengo cerebro.» | No tiene clave de API | Abre `http://` + la IP del buddy + `/settings#cerebro` desde tu misma red y escríbela |
| «Mi clave no sirve.» | El servicio rechazó la clave de API | Escríbela otra vez en `/settings#cerebro` |
| «No pude pensar eso.», al acercar una tarjeta | No hay internet, o el servicio no respondió | Revisa la red e inténtalo de nuevo |
| Seis números bajo la palabra «PIN» | Alguien en tu red quiere cambiar algo desde la página | Si eres tú, escríbelos ahí. Si no, no hagas nada: se van en dos minutos |
| La página dice «Demasiados intentos» | Se escribió mal el PIN o la contraseña cinco veces | Espera un minuto |
| Olvidaste la contraseña del buddy | — | Mantén BOOT 10 s: borra todos los ajustes, también la red, lo que sabe de ti y tus recordatorios |
| A las caricias siempre responde con las mismas frases | No hay internet: está usando las suyas | Revisa la red |
| La cara se ve, pero no reacciona al tacto | Puede ser el cable del pad, o un firmware compilado sin las tablas de Berry | [Montaje](../../../hardware/buddy-s3-display.md) y [arranque](../../../README.md#arranque-en-5-minutos) |
| Se apagó el router y no vuelve | Reintenta solo, sin mostrar el QR | Espera a que vuelva la red |

Si no está en la lista, [abre una issue](https://github.com/HackLab-Oriente/desktop-buddy/issues) y cuenta qué ves en la pantalla.
