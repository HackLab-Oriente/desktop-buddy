# Conectarlo al WiFi

No necesitas computador ni instalar una app: basta un teléfono.

## La primera vez

1. **Enciende el buddy.** Si no tiene ninguna red guardada, la pantalla muestra un código QR y dice «Escanea el QR».
2. **Escanéalo con la cámara del teléfono**, a unos 10–20 cm. El teléfono se une a una red que se llama `buddy-` y cuatro caracteres.
3. **Espera a que se abra la página «Configuración Wi-Fi».** Si no aparece, abre `http://192.168.4.1/setup` en el navegador.
4. **Escribe el nombre y la contraseña de tu red** y toca «Conectar». El buddy prueba la red ahí mismo, hasta un minuto. Cuando la página diga «¡Conectado!», se reinicia y ya está en tu red.

Tu red tiene que estar encendida y cerca, porque el buddy la prueba antes de guardarla. Y tiene que ser de **2,4 GHz**: el buddy no ve las de 5 GHz.

## Si te equivocas en la contraseña

La misma página te dice qué falló y te deja corregirlo. El buddy no se reinicia ni pierde la red que tenía antes.

Si durante la prueba el teléfono se sale de la red del buddy, vuelve a unirte: la página sigue donde estaba.

Si la cambiaste desde **Ajustes** y la contraseña estaba mal, el QR aparece a los 30 segundos para que la corrijas. Pasa una vez por arranque; después, usa el botón BOOT.

## Cambiar de red

Mantén presionado el botón **BOOT** de la placa durante **3 segundos** y suéltalo cuando aparezca el QR. Funciona aunque el buddy esté conectado.

Si se lo vas a dar a otra persona, mantenlo **10 segundos**: así borra también [lo que sabe de ti](memoria.md) y tus recordatorios.

Si el buddy está en tu red, también puedes cambiarla desde un navegador, en la página **Ajustes**, en **Red WiFi** (`http://` + la IP del buddy + `/settings`).

## Cerrar el QR sin configurar nada

Mantén el dedo **10 segundos** en el pad. El buddy vuelve a su cara y reintenta la red que tenía. También se cierra solo a los 10 minutos si nadie se conecta, y a los 30 en cualquier caso.

## Qué sigue funcionando sin internet

La cara, las luces, las reacciones al tacto y las frases que trae escritas. Lo que no puede hacer es conversar, porque para eso consulta un servicio en internet.

:::note
Para conversar, el buddy necesita una clave de API. Se pone en la página **Ajustes**, en **Cerebro**, desde un navegador en la misma red. Hazlo en una red de confianza: la página no va cifrada.
:::
