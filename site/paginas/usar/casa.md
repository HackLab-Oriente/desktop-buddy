# Tu casa con Home Assistant

Si tienes [Home Assistant](https://www.home-assistant.io/), tu buddy puede pasarle tus
órdenes: las luces, la barredora y lo demás que le hayas permitido a su asistente, Assist.

## Conectarlo

1. En Home Assistant, crea una cuenta para el buddy en Ajustes, Personas, **sin** permisos
   de administrador. La clave vale lo mismo que la cuenta que la crea.
2. Entra con esa cuenta, abre su perfil, pestaña Seguridad, y crea un token de acceso de
   larga duración. Cópialo: solo se ve una vez.
3. En la página del buddy, abre Acciones y entra en Tu casa. Pon la dirección, como
   `http://192.168.1.20:8123`, y pega el token en la clave de acceso.
4. Escribe cómo se llaman tus cosas, con los mismos nombres de allí: «Luces: Estudio,
   Cocina y Lámpara roja. Una barredora, que se llama Rosita».
5. En Probar, envía «qué luces están encendidas».

Tiene que ser una dirección de tu red local, con `http`. El token viaja sin cifrar por tu
red, así que no lo hagas en la de un taller. Y si vas a llevar el buddy a otra parte, pulsa
Quitar antes: en otra red, esa dirección puede ser de otra persona.

## Qué pedirle

Háblale como siempre: «apaga la sala», «pon la lámpara del escritorio al 30 %», «¿qué luces
están encendidas?», «que barra la cocina». Él lo traduce a una frase que Home Assistant
entienda.

No puede enseñarte cámaras, ni abre puertas o garajes, ni toca cerraduras o alarmas.

:::caution
Lo que contesta tu casa viaja a Claude, de Anthropic, con las preguntas siguientes, y al
servicio de voz si tu buddy habla.
:::

## Qué no conviene permitirle

Al buddy le habla cualquiera que esté cerca. En Home Assistant, en Ajustes, Asistentes de
voz, Exponer, quita los garajes, las puertas y las alarmas.

## Si no funciona

| Dice | Qué hacer |
|---|---|
| Home Assistant no me contesta | Mira que esté encendido y en la misma red. Si usas un nombre `.local`, prueba con la IP. La orden pudo hacerse: míralo antes de repetirla |
| No acepta mi clave | Crea otro token y ponlo en Acciones |
| Que no conoce ese aparato o no entendió | Mira que esté expuesto a Assist, y pídelo con el nombre que tiene allí |
