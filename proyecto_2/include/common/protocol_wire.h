#ifndef COMMON_PROTOCOL_WIRE_H
#define COMMON_PROTOCOL_WIRE_H

/* Wire constants shared by firmware, userspace and kernel; no C library types. */
/* Identificadores del inicio de trama */
/* El inicio de trama se identifica al encontrar una secuencia de bytes alteranada,
 * todos los bytes leidos antes del inicio son descartados.
 * ej. 'A5 5A' es un inicio de trama valido para 2 bytes
 * La lectura del inicio de trama debe ser byte a byte, despues de eso se pueden leer bytes
 * en paquetes para cada componente.
*/
#define PROTOCOL_MAGIC_0 0xA5u
#define PROTOCOL_MAGIC_1 0x5Au

/* Versión del protocolo */
#define PROTOCOL_VERSION 1u

/* Tamaños de los componentes de una trama */
#define PROTOCOL_HEADER_BYTES    2u
#define PROTOCOL_VERSION_BYTES   1u
#define PROTOCOL_RELEVANCE_BYTES 1u
#define PROTOCOL_LENGTH_BYTES    4u
#define PROTOCOL_PAYLOAD_BYTES   512u
#define PROTOCOL_CRC_BYTES       2u

/* Offsets de los componentes de la trama */
#define PROTOCOL_HEADER_OFFSET    0u
#define PROTOCOL_VERSION_OFFSET   PROTOCOL_HEADER_BYTES
#define PROTOCOL_RELEVANCE_OFFSET \
    (PROTOCOL_VERSION_OFFSET + PROTOCOL_VERSION_BYTES)
#define PROTOCOL_LENGTH_OFFSET \
    (PROTOCOL_RELEVANCE_OFFSET + PROTOCOL_RELEVANCE_BYTES)
#define PROTOCOL_PAYLOAD_OFFSET  \
    (PROTOCOL_LENGTH_OFFSET + PROTOCOL_LENGTH_BYTES)
#define PROTOCOL_CRC_OFFSET \
    (PROTOCOL_PAYLOAD_OFFSET + PROTOCOL_PAYLOAD_BYTES)

/* Tamaños de una trama */
#define PROTOCOL_FRAME_BYTES \
    (PROTOCOL_CRC_OFFSET + PROTOCOL_CRC_BYTES)

/* Confirmacion de trama */
/* La confirmacion de trama requiere obtener una secuencia de bytes alternada. Todos
 * los bytes antes de la confirmacion son descartados.
 * ej. 'E7 7E' es ACK valido para 2 bytes
 * ej. 'D9 9D' es NACK valido para 2 bytes
 * La confirmacion de trama indica la recepcion correcta de trama. La lectura
 * de esta debe hacerse byte a byte. La escritura puede hacerse completa
*/
#define PROTOCOL_ACK_BYTES 4u

#define PROTOCOL_ACK_0 0xE7u
#define PROTOCOL_ACK_1 0x7Eu

#define PROTOCOL_NACK_0 0xD9u
#define PROTOCOL_NACK_1 0x9Du

#define PROTOCOL_MAX_ATTEMPTS 300
/* 
 * NOTA: la identificacion de inicio de trama y confirmacion de protocolo sirven como una sincronizacion
 * entre los dispositivos
*/

#endif
