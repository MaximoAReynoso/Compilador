#include "tabla_simbolos.h"
#include "errores.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define MAX_NIVELES_AMBITO 32

/* Estado de la Pila de Ámbitos (Scope Stack) */
static char *pila_ambitos[MAX_NIVELES_AMBITO];
static int tope_ambitos = 0;
static char buffer_ambito_actual[512] = "";

/* Hash para la tabla hash interna */
static unsigned hash(const char *lexema) {
    unsigned hash_value = 0;
    if (!lexema) return 0;
    while (*lexema != '\0') {
        hash_value = (hash_value * 31) + (unsigned char)(*lexema);
        lexema++;
    }
    return hash_value % TAM_TABLA;
}

void inicializar_tabla(TablaSimbolos *tabla) {
    if (!tabla) return;
    for (int i = 0; i < TAM_TABLA; i++) {
        tabla->entradas[i] = NULL;
    }
}

Simbolo *buscar_simbolo(TablaSimbolos *tabla, const char *lexema) {
    if (!tabla || !lexema) return NULL;
    unsigned index = hash(lexema);
    Simbolo *actual = tabla->entradas[index];

    while (actual != NULL) {
        if (actual->lexema && strcmp(actual->lexema, lexema) == 0) {
            return actual;
        }
        actual = actual->siguiente;
    }
    return NULL;
}

Simbolo *insertar_simbolo(TablaSimbolos *tabla, const char *lexema, int token) {
    if (!tabla || !lexema) return NULL;

    Simbolo *existe = buscar_simbolo(tabla, lexema);
    if (existe != NULL) {
        existe->cantidad++;
        return existe;
    }

    unsigned index = hash(lexema);
    Simbolo *nuevo_simbolo = calloc(1, sizeof(Simbolo));
    if (nuevo_simbolo == NULL) {
        return NULL;
    }

    nuevo_simbolo->lexema = strdup(lexema);
    if (nuevo_simbolo->lexema == NULL) {
        free(nuevo_simbolo);
        return NULL;
    }

    nuevo_simbolo->token = token;
    nuevo_simbolo->cantidad = 1;
    nuevo_simbolo->tipo = TIPO_NO_ASIGNADO;
    nuevo_simbolo->uso = USO_NO_ASIGNADO;
    nuevo_simbolo->siguiente = tabla->entradas[index];
    tabla->entradas[index] = nuevo_simbolo;

    return nuevo_simbolo;
}

Simbolo *mover_ocurrencia(TablaSimbolos *tabla, Simbolo *simbolo, const char *nuevo_lexema) {
    if (tabla == NULL || simbolo == NULL || nuevo_lexema == NULL) {
        return NULL;
    }

    Simbolo *destino = insertar_simbolo(tabla, nuevo_lexema, simbolo->token);
    if (destino == NULL || destino == simbolo) {
        return destino;
    }

    if (simbolo->cantidad > 1) {
        simbolo->cantidad--;
        return destino;
    }

    unsigned index = hash(simbolo->lexema);
    Simbolo **actual = &tabla->entradas[index];
    while (*actual != NULL && *actual != simbolo) {
        actual = &(*actual)->siguiente;
    }
    if (*actual == simbolo) {
        *actual = simbolo->siguiente;
        if (simbolo->lexema) free(simbolo->lexema);
        if (simbolo->nombre_original) free(simbolo->nombre_original);
        if (simbolo->ambito) free(simbolo->ambito);
        if (simbolo->codigo_clase) free(simbolo->codigo_clase);
        if (simbolo->tipo_clase) free(simbolo->tipo_clase);
        free(simbolo);
    }

    return destino;
}

void modificar_lexema(Simbolo *simbolo, const char *nuevo_lexema) {
    if (simbolo == NULL || nuevo_lexema == NULL) return;
    char *nuevo = strdup(nuevo_lexema);
    if (nuevo == NULL) return;
    free(simbolo->lexema);
    simbolo->lexema = nuevo;
}

static void liberar_simbolo(Simbolo *s) {
    if (!s) return;
    if (s->lexema) free(s->lexema);
    if (s->nombre_original) free(s->nombre_original);
    if (s->ambito) free(s->ambito);
    if (s->codigo_clase) free(s->codigo_clase);
    if (s->tipo_clase) free(s->tipo_clase);
    
    // Liberar parámetros formales si es función
    ParametroFormal *pf = s->parametros;
    while (pf != NULL) {
        ParametroFormal *sig = pf->siguiente;
        if (pf->nombre) free(pf->nombre);
        free(pf);
        pf = sig;
    }

    // Liberar atributos de clase si los hay
    AtributoClase *at = s->atributos;
    while (at != NULL) {
        AtributoClase *sig = at->siguiente;
        if (at->nombre) free(at->nombre);
        free(at);
        at = sig;
    }

    // Liberar clases base si las hay
    if (s->clases_padre) {
        for (int i = 0; i < s->cant_padres; i++) {
            if (s->clases_padre[i]) free(s->clases_padre[i]);
        }
        free(s->clases_padre);
    }

    free(s);
}

void destruir_tabla(TablaSimbolos *tabla) {
    if (!tabla) return;
    for (int i = 0; i < TAM_TABLA; i++) {
        Simbolo *actual = tabla->entradas[i];
        while (actual != NULL) {
            Simbolo *temp = actual;
            actual = actual->siguiente;
            liberar_simbolo(temp);
        }
        tabla->entradas[i] = NULL;
    }
}

const char *tipo_dato_a_string(TipoDato tipo) {
    switch (tipo) {
        case TIPO_INTEGER: return "INTEGER";
        case TIPO_SINGLEF: return "SINGLEF";
        case TIPO_CLASE:   return "CLASE";
        case TIPO_VOID:    return "VOID";
        case TIPO_CADENA:  return "CADENA";
        default:           return "-";
    }
}

const char *uso_simbolo_a_string(UsoSimbolo uso) {
    switch (uso) {
        case USO_VARIABLE:           return "VARIABLE";
        case USO_PARAMETRO:          return "PARAMETRO";
        case USO_FUNCION:            return "FUNCION";
        case USO_CLASE:              return "CLASE";
        case USO_OBJETO:             return "OBJETO";
        case USO_CONSTANTE:          return "CONSTANTE";
        case USO_VARIABLE_COMPTIME:  return "COMPTIME";
        default:                     return "-";
    }
}

/* Ámbitos y name mangling */

static void actualizar_buffer_ambito(void) {
    buffer_ambito_actual[0] = '\0';
    for (int i = 0; i < tope_ambitos; i++) {
        if (i > 0) {
            strcat(buffer_ambito_actual, ":");
        }
        strcat(buffer_ambito_actual, pila_ambitos[i]);
    }
}

void inicializar_gestor_ambitos(void) {
    destruir_gestor_ambitos();
    tope_ambitos = 0;
    /* Ámbito inicial raíz */
    pila_ambitos[tope_ambitos++] = strdup("main");
    actualizar_buffer_ambito();
}

void destruir_gestor_ambitos(void) {
    for (int i = 0; i < tope_ambitos; i++) {
        if (pila_ambitos[i]) {
            free(pila_ambitos[i]);
            pila_ambitos[i] = NULL;
        }
    }
    tope_ambitos = 0;
    buffer_ambito_actual[0] = '\0';
}

void entrar_ambito(const char *subambito) {
    if (!subambito) return;
    if (tope_ambitos >= MAX_NIVELES_AMBITO) {
        fprintf(stderr, "Error interno: Profundidad máxima de ámbitos excedida.\n");
        return;
    }
    pila_ambitos[tope_ambitos++] = strdup(subambito);
    actualizar_buffer_ambito();
}

void salir_ambito(void) {
    if (tope_ambitos > 1) { // Mantener siempre al menos el ámbito base "main"
        free(pila_ambitos[--tope_ambitos]);
        pila_ambitos[tope_ambitos] = NULL;
        actualizar_buffer_ambito();
    }
}

const char *obtener_ambito_actual(void) {
    return buffer_ambito_actual;
}

char *construir_mangled_name(const char *nombre, const char *ambito) {
    if (!nombre) return NULL;
    if (!ambito || strlen(ambito) == 0) {
        return strdup(nombre);
    }
    char buffer[1024];
    snprintf(buffer, sizeof(buffer), "%s:%s", nombre, ambito);
    return strdup(buffer);
}

Simbolo *buscar_en_ambito_actual(TablaSimbolos *tabla, const char *nombre) {
    if (!tabla || !nombre) return NULL;
    char *clave = construir_mangled_name(nombre, obtener_ambito_actual());
    Simbolo *s = buscar_simbolo(tabla, clave);
    free(clave);
    return s;
}

Simbolo *buscar_identificador_semantico(TablaSimbolos *tabla, const char *nombre) {
    if (!tabla || !nombre) return NULL;

    char scope_temp[512];
    for (int nivel = tope_ambitos; nivel >= 1; nivel--) {
        scope_temp[0] = '\0';
        for (int i = 0; i < nivel; i++) {
            if (i > 0) strcat(scope_temp, ":");
            strcat(scope_temp, pila_ambitos[i]);
        }
        char *clave = construir_mangled_name(nombre, scope_temp);
        Simbolo *s = buscar_simbolo(tabla, clave);
        free(clave);
        if (s != NULL && s->uso != USO_NO_ASIGNADO) {
            return s;
        }
    }

    Simbolo *global = buscar_simbolo(tabla, nombre);
    if (global && global->uso != USO_NO_ASIGNADO) {
        return global;
    }

    return NULL;
}

Simbolo *declarar_identificador(
    TablaSimbolos *tabla,
    const char *nombre,
    int token,
    TipoDato tipo,
    UsoSimbolo uso,
    int linea
) {
    if (!tabla || !nombre) return NULL;

    const char *ambito = obtener_ambito_actual();
    Simbolo *existente = buscar_en_ambito_actual(tabla, nombre);

    if (existente != NULL && existente->uso != USO_NO_ASIGNADO) {
        registrar_error(
            ETAPA_SEMANTICO,
            linea,
            "Variable o identificador '%s' redeclarado en el ámbito actual '%s'.",
            nombre,
            ambito
        );
        return NULL;
    }

    char *clave = construir_mangled_name(nombre, ambito);
    Simbolo *nuevo = insertar_simbolo(tabla, clave, token);
    free(clave);

    if (nuevo) {
        nuevo->nombre_original = strdup(nombre);
        nuevo->ambito = strdup(ambito);
        nuevo->tipo = tipo;
        nuevo->uso = uso;
    }

    return nuevo;
}

void imprimir_tabla(TablaSimbolos *tabla) {
    if (!tabla) return;
    printf("\n========================================================================================\n");
    printf("                               TABLA DE SÍMBOLOS                                        \n");
    printf("========================================================================================\n");
    printf("%-28s %-12s %-10s %-12s %-16s %-10s\n",
           "LEXEMA / CLAVE", "TOKEN", "TIPO", "USO", "ÁMBITO", "CANTIDAD");
    printf("----------------------------------------------------------------------------------------\n");

    for (int i = 0; i < TAM_TABLA; i++) {
        Simbolo *actual = tabla->entradas[i];
        while (actual != NULL) {
            printf("%-28s %-12d %-10s %-12s %-16s %-10u\n",
                   actual->lexema ? actual->lexema : "?",
                   actual->token,
                   tipo_dato_a_string(actual->tipo),
                   uso_simbolo_a_string(actual->uso),
                   actual->ambito ? actual->ambito : "-",
                   actual->cantidad);
            actual = actual->siguiente;
        }
    }
    printf("========================================================================================\n\n");
}

Simbolo *buscar_clase_por_tipo(TablaSimbolos *ts, const char *tipo_clase) {
    if (!ts || !tipo_clase) return NULL;
    Simbolo *cls = buscar_simbolo(ts, tipo_clase);
    if (cls && cls->uso == USO_CLASE) return cls;
    cls = buscar_identificador_semantico(ts, tipo_clase);
    if (cls && cls->uso == USO_CLASE) return cls;
    return NULL;
}

static bool clase_ya_visitada(Simbolo **visitados, int cant, Simbolo *cls) {
    for (int i = 0; i < cant; i++) {
        if (visitados[i] == cls) return true;
    }
    return false;
}

static bool clase_hereda_de_rec(TablaSimbolos *ts, Simbolo *cls, Simbolo *objetivo, Simbolo **visitados, int *cant_vis) {
    if (!ts || !cls || !objetivo) return false;
    if (cls == objetivo) return true;
    if (*cant_vis >= 64 || clase_ya_visitada(visitados, *cant_vis, cls)) return false;
    visitados[(*cant_vis)++] = cls;

    for (int p = 0; p < cls->cant_padres; p++) {
        Simbolo *padre = buscar_clase_por_tipo(ts, cls->clases_padre[p]);
        if (padre && clase_hereda_de_rec(ts, padre, objetivo, visitados, cant_vis)) {
            return true;
        }
    }
    return false;
}

bool clase_hereda_de(TablaSimbolos *ts, Simbolo *cls, Simbolo *objetivo) {
    Simbolo *visitados[64];
    int cant_vis = 0;
    return clase_hereda_de_rec(ts, cls, objetivo, visitados, &cant_vis);
}

static void recolectar_atributos_rec(
    TablaSimbolos *ts,
    Simbolo *cls,
    AtributoClase **lista_attrs,
    int *cant,
    int max_attrs,
    Simbolo **visitados,
    int *cant_vis
) {
    if (!ts || !cls || !lista_attrs || !cant) return;
    if (*cant_vis >= 64 || clase_ya_visitada(visitados, *cant_vis, cls)) return;
    visitados[(*cant_vis)++] = cls;

    for (int p = 0; p < cls->cant_padres; p++) {
        Simbolo *padre = buscar_clase_por_tipo(ts, cls->clases_padre[p]);
        if (padre) {
            recolectar_atributos_rec(ts, padre, lista_attrs, cant, max_attrs, visitados, cant_vis);
        }
    }
    for (AtributoClase *at = cls->atributos; at != NULL; at = at->siguiente) {
        bool duplicado = false;
        for (int k = 0; k < *cant; k++) {
            if (strcmp(lista_attrs[k]->nombre, at->nombre) == 0) {
                lista_attrs[k] = at;
                duplicado = true;
                break;
            }
        }
        if (!duplicado && *cant < max_attrs) {
            lista_attrs[(*cant)++] = at;
        }
    }
}

int recolectar_atributos_jerarquia(TablaSimbolos *ts, Simbolo *cls, AtributoClase **lista_attrs, int max_attrs) {
    if (!ts || !cls || !lista_attrs || max_attrs <= 0) return 0;
    int cant = 0;
    Simbolo *visitados[64];
    int cant_vis = 0;
    recolectar_atributos_rec(ts, cls, lista_attrs, &cant, max_attrs, visitados, &cant_vis);
    return cant;
}

bool clases_tienen_misma_estructura(TablaSimbolos *ts, Simbolo *c1, Simbolo *c2) {
    if (!ts || !c1 || !c2) return false;
    AtributoClase *a1[64];
    AtributoClase *a2[64];
    int n1 = recolectar_atributos_jerarquia(ts, c1, a1, 64);
    int n2 = recolectar_atributos_jerarquia(ts, c2, a2, 64);
    if (n1 != n2) return false;

    for (int i = 0; i < n1; i++) {
        if (a1[i]->tipo != a2[i]->tipo) return false;
    }
    return true;
}

static bool buscar_miembro_en_clase_directa(TablaSimbolos *ts, Simbolo *cls, const char *nombre, ResultadoBusquedaMiembro *res) {
    if (!cls || !nombre) return false;

    for (AtributoClase *at = cls->atributos; at != NULL; at = at->siguiente) {
        if (strcmp(at->nombre, nombre) == 0) {
            if (res) {
                res->nombre_clase_origen = cls->nombre_original ? cls->nombre_original : cls->lexema;
                res->simbolo_clase_origen = cls;
                res->tipo = at->tipo;
                res->uso = USO_VARIABLE;
                res->simbolo_metodo = NULL;
            }
            return true;
        }
    }

    char ambito_clase[256];
    snprintf(ambito_clase, sizeof(ambito_clase), "%s:%s",
             cls->ambito ? cls->ambito : "main",
             cls->nombre_original ? cls->nombre_original : cls->lexema);
    char *mangled_metodo = construir_mangled_name(nombre, ambito_clase);
    Simbolo *metodo = buscar_simbolo(ts, mangled_metodo);
    free(mangled_metodo);

    if (metodo != NULL && metodo->uso == USO_FUNCION) {
        if (res) {
            res->nombre_clase_origen = cls->nombre_original ? cls->nombre_original : cls->lexema;
            res->simbolo_clase_origen = cls;
            res->tipo = (metodo->tipo_retorno != TIPO_NO_ASIGNADO) ? metodo->tipo_retorno : metodo->tipo;
            res->uso = USO_FUNCION;
            res->simbolo_metodo = metodo;
        }
        return true;
    }

    return false;
}

/* Retorna: 0 = no encontrado, 1 = encontrado único, 2 = ambiguo */
static int resolver_miembro_rec(
    TablaSimbolos *ts,
    Simbolo *cls,
    const char *nombre,
    ResultadoBusquedaMiembro *res_final,
    const char **base1_out,
    const char **base2_out,
    Simbolo **visitados,
    int *cant_vis
) {
    if (!cls || *cant_vis >= 64 || clase_ya_visitada(visitados, *cant_vis, cls)) return 0;
    visitados[(*cant_vis)++] = cls;

    ResultadoBusquedaMiembro res_propia;
    if (buscar_miembro_en_clase_directa(ts, cls, nombre, &res_propia)) {
        if (res_final) *res_final = res_propia;
        return 1;
    }

    if (cls->cant_padres == 0 || cls->clases_padre == NULL) {
        return 0;
    }

    int encontradas = 0;
    ResultadoBusquedaMiembro res_hallada;
    const char *primera_base = NULL;
    const char *segunda_base = NULL;

    for (int i = 0; i < cls->cant_padres; i++) {
        Simbolo *padre = buscar_clase_por_tipo(ts, cls->clases_padre[i]);
        if (!padre) continue;

        ResultadoBusquedaMiembro res_p;
        const char *b1 = NULL, *b2 = NULL;
        Simbolo *vis_rama[64];
        int cant_rama = *cant_vis;
        memcpy(vis_rama, visitados, cant_rama * sizeof(Simbolo *));

        int estado_p = resolver_miembro_rec(ts, padre, nombre, &res_p, &b1, &b2, vis_rama, &cant_rama);
        if (estado_p == 2) {
            if (base1_out) *base1_out = b1;
            if (base2_out) *base2_out = b2;
            return 2;
        } else if (estado_p == 1) {
            if (encontradas == 0) {
                encontradas = 1;
                res_hallada = res_p;
                primera_base = res_p.nombre_clase_origen;
            } else if (res_p.simbolo_clase_origen != res_hallada.simbolo_clase_origen) {
                encontradas++;
                segunda_base = res_p.nombre_clase_origen;
            }
        }
    }

    if (encontradas > 1) {
        if (base1_out) *base1_out = primera_base;
        if (base2_out) *base2_out = segunda_base;
        return 2;
    }

    if (encontradas == 1) {
        if (res_final) *res_final = res_hallada;
        return 1;
    }

    return 0;
}

bool resolver_miembro_herencia_silencioso(TablaSimbolos *ts, Simbolo *cls, const char *nombre, ResultadoBusquedaMiembro *res_final) {
    if (!cls) return false;
    Simbolo *visitados[64];
    int cant_vis = 0;
    return resolver_miembro_rec(ts, cls, nombre, res_final, NULL, NULL, visitados, &cant_vis) == 1;
}

bool resolver_miembro_herencia(TablaSimbolos *ts, Simbolo *cls, const char *nombre, int linea, ResultadoBusquedaMiembro *res_final) {
    if (!cls) return false;

    Simbolo *visitados[64];
    int cant_vis = 0;
    const char *primera_base = NULL;
    const char *segunda_base = NULL;
    int estado = resolver_miembro_rec(ts, cls, nombre, res_final, &primera_base, &segunda_base, visitados, &cant_vis);

    if (estado == 1) {
        return true;
    }
    if (estado == 2) {
        registrar_error(
            ETAPA_SEMANTICO,
            linea,
            "Ambigüedad por herencia múltiple (Tema 32 - Opción 3): el miembro '%s' se encuentra en más de una clase base ('%s' y '%s').",
            nombre,
            primera_base ? primera_base : "?",
            segunda_base ? segunda_base : "?"
        );
        return false;
    }

    if (cls->cant_padres == 0 || cls->clases_padre == NULL) {
        registrar_error(
            ETAPA_SEMANTICO,
            linea,
            "El miembro '%s' no está declarado en la clase '%s'.",
            nombre,
            cls->nombre_original ? cls->nombre_original : cls->lexema
        );
    } else {
        registrar_error(
            ETAPA_SEMANTICO,
            linea,
            "El miembro '%s' no está declarado en la clase '%s' ni en sus clases heredadas.",
            nombre,
            cls->nombre_original ? cls->nombre_original : cls->lexema
        );
    }
    return false;
}