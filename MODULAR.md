# Menú modular para Waveshare ESP32-S3-LCD-0.85

El entorno `modular` muestra RCM JIG, Luces RGB y Sistema. El arranque normal abre el menú. Algunos reinicios por software pueden recuperar una aplicación directamente. El entorno original sigue siendo el predeterminado en PlatformIO.

Para compilar el menú usa `pio run -e modular`. Para instalarlo usa `pio run -e modular -t upload`. La instalación reemplaza el firmware activo de la placa. Todas las aplicaciones incluidas quedan disponibles sin volver a grabar la placa. Añadir código nuevo requiere otra compilación e instalación.

## Batería

El menú muestra el porcentaje estimado de una celda de litio de 3,7 V. Cada cinco segundos se promedian 16 lecturas de GPIO1 y se aplica un filtro para reducir las fluctuaciones. El divisor R27/R32 del [esquema de Waveshare](https://files.waveshare.com/wiki/ESP32-S3-LCD-0.85/ESP32-S3-LCD-0.85-Schematic.pdf) reduce la tensión a un tercio. La lectura y la calibración utilizan la misma atenuación de 11 dB. Si la tensión calculada queda fuera de 2500 a 4350 mV, aparece `BAT N.D.` en vez de un porcentaje. Consulta la tercera página de Sistema para ver la medición. La carga por USB y el consumo pueden alterar la estimación. La lectura no detecta de forma fiable si hay una batería conectada.

## Controles

- En el menú, pulsa `+` para avanzar o `-` para retroceder. La lista es circular.
- Pulsa y suelta PWR para abrir la aplicación seleccionada.
- Pulsa `-` para volver al menú conservando la selección. Una aplicación puede bloquear temporalmente la salida con `canLeave()`, por ejemplo durante el uso del disco USB. El botón `+` controla la aplicación. En luces cambia el color y al salir se apaga el anillo.
- Mantén PWR durante 1,5 segundos para cortar la alimentación de batería desde cualquier pantalla. Si sigue conectado por USB, el equipo puede quedar en APAGANDO hasta que se desconecte o reinicie.

Para entrar en BOOT con la placa apagada, mantén pulsado `-` mientras conectas el USB y suéltalo tras el arranque. El [ESP32-S3 lee GPIO0 al reiniciarse](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/advanced-topics/boot-mode-selection.html), incluso sin USB. Evita mantener pulsado `-` al encender o reiniciar si quieres iniciar el menú.

## Sistema

PWR abre la primera página. Cada pulsación de `+` avanza una página y después de la tercera vuelve a la primera. Pulsa `-` para salir.

| Página | Información |
| --- | --- |
| 1. Sistema | Capacidad de flash, PSRAM y estado de los LED |
| 2. MicroSD | Espacio usado y capacidad del volumen en GB decimales (1 GB = 1 000 000 000 bytes) |
| 3. Batería | Tensión de la batería en milivoltios, actualizada cada cinco segundos |

La página de microSD consulta la tarjeta al entrar y la desmonta al terminar. Espera a que desaparezca LEYENDO antes de retirarla. Para actualizar los datos, vuelve a esa página con `+`. La capacidad del volumen puede ser inferior a la indicada en la tarjeta. Si no se puede montar, se muestra SIN TARJETA O NO LEGIBLE. El firmware no intenta formatearla.

Según el [pinout de Waveshare](https://docs.waveshare.com/ESP32-S3-LCD-0.85), la ranura utiliza SDMMC con CLK en GPIO16, CMD en GPIO15 y D0 a D3 en GPIO17, 18, 13 y 14.

## Archivos

| Archivo | Función |
| --- | --- |
| `src/main.cpp` | Firmware original |
| `src/display.*` y `src/leds.*` | Controladores de pantalla y luces |
| `src/launcher/main.cpp` | Menú, botones y selección |
| `src/launcher/app.h` | Interfaz común y datos de la placa |
| `src/launcher/apps.cpp` | Luces RGB y Sistema |
| `src/launcher/battery.cpp` | Medición y estimación de carga |
| `src/launcher/apps_rcm.cpp` | Aplicación RCM JIG |

## Añadir aplicaciones

1. Crea una clase derivada de `App` en un archivo .cpp dentro de `src/launcher/`. Hay ejemplos en [apps.cpp](src/launcher/apps.cpp).
2. Asigna un nombre al constructor de `App`. Usa hasta 16 caracteres por línea en mayúsculas sin tildes, números, espacios o los símbolos + - .
3. Implementa `enter` para preparar la vista. Usa `press` para el botón `+`, `tick` para actualizaciones periódicas y `leave` para liberar recursos al salir o apagar. El menú consulta `canLeave()` antes de salir con `-`. Devuelve `true` por defecto. Evita esperas bloqueantes para que los botones sigan respondiendo.
4. Declara la referencia a la instancia en [app.h](src/launcher/app.h) y añade su dirección a `apps` en [main.cpp](src/launcher/main.cpp). El orden del registro determina el orden del menú y la lista se desplaza automáticamente.
