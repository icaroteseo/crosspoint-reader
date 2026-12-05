# Calendario: script de Google para el X4

`Code.gs` es un Google Apps Script que entrega los eventos de **una** cuenta de Google como JSON. El X4 lo descarga por WiFi y lo guarda en la SD. Se despliega una copia por cada cuenta que quieras ver.

## Desplegar (una vez por cuenta)

1. Entra a <https://script.google.com> con la cuenta cuyo calendario quieres ver y crea un **Proyecto nuevo**.
2. Borra el contenido de `Code.gs` del editor y pega el de este archivo.
3. **Configuración del proyecto** (engrane):
   - **Zona horaria:** pon la tuya. Las horas se envían ya convertidas a esa zona.
   - **Propiedades de la secuencia de comandos:** añade `KEY` con una clave larga y aleatoria (por ejemplo 32 caracteres). Es la contraseña de tu agenda.
4. En el editor, elige la función `previewSnapshot` y pulsa **Ejecutar**. Acepta el permiso de lectura del calendario. En el registro debes ver tus eventos.
5. **Implementar → Nueva implementación → Aplicación web**:
   - **Ejecutar como:** Yo
   - **Quién tiene acceso:** Cualquier usuario
6. Copia la URL que termina en `/exec`.

La URL para el X4 es esa más la clave:

```
https://script.google.com/macros/s/XXXXXXXX/exec?k=TU_CLAVE
```

Ábrela en el navegador: debe mostrar un JSON que empieza con `{"v":1,"gen":...`. Si muestra `{"v":1,"error":"bad key"}`, la clave no coincide.

## Qué eventos incluye

- Desde el día 1 del mes actual hasta el último día del mes siguiente.
- Solo los calendarios que tienes marcados en la barra lateral de Google Calendar.
- No incluye eventos que rechazaste.

## Cuidado con la URL

Quien tenga la URL completa puede leer tu agenda. No la subas a un repositorio ni la compartas. Si se filtra, cambia `KEY` en las propiedades del script; no hace falta volver a implementar.

## Después de editar el script

Los cambios no llegan a la URL hasta que haces **Implementar → Gestionar implementaciones → Editar → Versión: Nueva versión**. Así la URL se mantiene.

## Formato (v1)

```json
{
  "v": 1,
  "gen": 1796467200,
  "tz": "America/Tijuana",
  "from": "2026-12-01",
  "to": "2027-01-31",
  "ev": [
    {"s": "2026-12-05T09:00", "e": "2026-12-05T10:00", "a": 0, "t": "Junta", "l": "Sala 2", "d": "Notas", "c": "Trabajo"},
    {"s": "2026-12-06", "e": "2026-12-07", "a": 1, "t": "Cumpleaños"}
  ]
}
```

`s`/`e` son hora local; en eventos de todo el día (`a: 1`) son fechas y `e` es el día siguiente al último. `l`, `d` y `c` son opcionales.
