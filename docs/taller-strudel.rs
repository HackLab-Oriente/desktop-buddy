// // Based on tidal cycles
// // Brian Eno

// // setcpm(140/4)
// //sound("bd*4, [- cp]*2, hh*8]").bank("RolandTR909")

// // insect, wind, jazz, metal, east, crow, space, numbers
// // sound("numbers:3")

// /*
// bd = bass drum - kick
// sd = snare drum - snare
// rim = aro
// hh = close hihat
// oh = open hihat
// lt = low tom
// mt = middle tom
// ht = high tom
// rd = ride
// cr = crash
// */

// // sound("bd [hh hh] sd [hh db]")
// // sound("[- hh*2] bd sd")

// // Banso de sonido
// // AkaiLinn, RhythmAce, RolandTR909, RolandTR707
// // sound("bd*4, [- cp]*2, hh*8]")
// // sound("bd*4 [- cp]*2 hh*8").bank("akaimpc60")
// // sound("bd*4, [- cp]*2, hh*8").bank("akaixr10")

// // setcpm(128/3)
// // sound("<bd hh rim hh>*4") // modifica el tiempo de la sección encerrada

// // sound("bd*4, [- sd]*2, hh*8").bank("RolandTR909")
// // My own
// setcpm(130/4)
// sound("bd*4, hh*8, [- cp]*5")

// // melodias
// /*
// Solfeo americano: C, D, E, F, G, A, B
// */
// // note("c e g b").sound("piano")
// // note("48 52 55 59").sound("piano")
// // note("C, F, G").sound("piano")
// /*
// note("0 0 4 2 0 1 1 1 2")
//   .s("sawtooth")
//   .scale("eb:minor")
//   .trans(-12)
//   .dec(0.2)
//   .gain(0.9)
// */

// // Variables
// let bajo = note("0 0 4 2 0 1 1 1 2")
//   .s("sawtooth")
//   .scale("eb:minor")
//   .trans(-12)
//   .dec(0.2)
//   .gain(0.9).room(0.5)

// bajo._pianoroll()

// // Canción

// // tempo
// setcpm(128/4)

// // drums
// const bateria = stack(
//   s("bd*4").bank("akailinn").dec(.2).gain(1),
//   s("[- sd]*2").bank("RolandTR909").dec(.8).gain(0.9),
//   s("hh*8").bank("RolandTR909").dec(.02).gain(0.6),
// )

// let bajo = note("<0 0 8 0 8 0 <0 2 9> 5>*8")
//   .s("sawtooth")
//   .scale("<eb:minor cb:minor>")
//   .trans(0)
//   .dec(0.2)
//   .gain(0.5).room(0.5).dist(0.7)

// let lead = note("<60 <62 68 66 65>>*8 ").gain(1.3)

// $: stack(
//   bateria, 
//   bajo,
//   lead
// )

// Drum & Bass
// tempo
// setcpm(180/4)

// let dr = s("bd:1 sd:2 - db:1 - sd:2 - -").gain(0.9)
// let hh = s("hh:4*8").gain(1.3)
// let bajo = s("supersaw").note("<1 4 3 [9 7]>*4").trans(24).dec(.8).gain(0.5).dist(0.2)
// let voice = s("<numbers:0>/4").echo(8, 1/8, .8)

// stack(
//   dr,
//   hh,
//   bajo,
//   voice
// )._scope()

// Champeta
// setcpm(108/4)

// stack(
//   s("<bd - bd ->*8"),
//   s("<[sd -]/8 [- sd] - sd>*8").gain(0.5),
//   s("<[hh -]*2 hh - [- hh*2]/2>*8").bank("RhythmAce"),
//   n("c2*2 g2 [- c#2]*2 [- f2]").scale("g:minor").trans(10).dec(0.56).gain(4.6)
// )

// Propia
// register: permite crear efectos personalizados
// lpf: low pass filter - filtra las frecuencias bajas
// lpenv: envolvente aplicado al filtro
setcpm(136/4)
register('gogoblu', (x, y) => y.lpf(100).lpenv(x * 9).lps(.2).lpd(.12))

// pad
$: n(irand(0)).s("supersaw")
  .beat(8, 16)
  .scale("eb:minor")
  .trans(0)
  .detune(1)
  .rel(5)
  .pan(rand.range(-1, 1))
  .slow(2)
  .fm("1.3").fmh("2.03").lpf("1000, 19200").gain(0)._scope()

$: n("<0 0 8 0 8 0 8 <0 2> 5 0 0 7 <0 3 9>>*16")
  .s("sawtooth")
  .scale("eb:minor")
  .trans(-12)
  .dist(.9)
  .gain(0.9)
  .dec(.2)
  .gogoblu(slider(0.389)).room(.45).delay(.2)._pianoroll()
$: stack(
  s("[db]*4").bank("tr909").dec(.9).dist(.9),
  s("[- hh]*4").bank("tr909").dec(.9),
  s("[- cp]*2").bank("tr909").dec(4.20),
).gain(1)._scope())

// switch angel