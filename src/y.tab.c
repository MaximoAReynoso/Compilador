/* original parser id follows */
/* yysccsid[] = "@(#)yaccpar	1.9 (Berkeley) 02/21/93" */
/* (use YYMAJOR/YYMINOR for ifdefs dependent on parser version) */

#define YYBYACC 1
#define YYMAJOR 2
#define YYMINOR 0
#define YYPATCH 20240109

#define YYEMPTY        (-1)
#define yyclearin      (yychar = YYEMPTY)
#define yyerrok        (yyerrflag = 0)
#define YYRECOVERING() (yyerrflag != 0)
#define YYENOMEM       (-2)
#define YYEOF          0
#undef YYBTYACC
#define YYBTYACC 0
#define YYDEBUGSTR YYPREFIX "debug"
#define YYPREFIX "yy"

#define YYPURE 0

#line 2 "src/gramatica.y"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tabla_simbolos.h"
#include "acciones_semanticas.h"
#include "polaca.h"
#include "errores.h"

extern int yylex(void);
extern int yylineno;
int cant_errores = 0;
void yyerror(const char *s);

static Simbolo *lista_vars_declaradas[64];
static int cant_vars_declaradas = 0;

/* Contexto FROM - REPEAT */
typedef struct {
    bool es_condicional;
    Simbolo *id_control;
    long cte1_val;
    long cte2_val;
    long cte3_val;
    Simbolo *cte1_sym;
    Simbolo *cte2_sym;
    Simbolo *cte3_sym;
    bool ascendente;
    int pos_inicio_prueba;
    int celda_bf;
} ContextoFrom;

static ContextoFrom pila_from[32];
static int tope_from = 0;

static long parsear_valor_entero(const char *lexema) {
    if (!lexema) return 0;
    char buf[64];
    strncpy(buf, lexema, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    char *d = strchr(buf, '$');
    if (d) *d = '\0';
    char *endptr;
    return strtol(buf, &endptr, 10);
}

static double parsear_valor_float(const char *lexema) {
    if (!lexema) return 0.0;
    char buf[64];
    strncpy(buf, lexema, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    for (int i = 0; buf[i] != '\0'; i++) {
        if (buf[i] == 's' || buf[i] == 'S') {
            buf[i] = 'e';
        }
    }
    return strtod(buf, NULL);
}

static Simbolo *pila_fn_decl[32];
static bool pila_fn_tiene_ret[32];
static int tope_fn_decl = 0;

/* Orden de evaluación de parámetros */
typedef struct {
    Simbolo *fn_simbolo;
    Simbolo *obj_receptor;
    Simbolo *cls_metodo;
    bool error_ya_reportado;
    char *nombre_fn;
    Polaca *args_polaca[16];
    bool args_comptime[16];
    int cant_args;
    int orden[16];
    int cant_orden;
    int linea;
} Invocacion;

static Invocacion pila_invocaciones[16];
static int tope_invocaciones = 0;

static void iniciar_invocacion_simbolo(Simbolo *fn_simbolo, Simbolo *obj_receptor, Simbolo *cls_metodo, bool error_ya_reportado, const char *nombre_fn, int linea) {
    if (tope_invocaciones < 16) {
        Invocacion *inv = &pila_invocaciones[tope_invocaciones++];
        inv->nombre_fn = strdup(nombre_fn ? nombre_fn : "");
        inv->fn_simbolo = fn_simbolo;
        inv->obj_receptor = obj_receptor;
        inv->cls_metodo = cls_metodo;
        inv->error_ya_reportado = error_ya_reportado;
        inv->cant_args = 0;
        inv->cant_orden = 0;
        inv->linea = linea;
    }
}

static void iniciar_invocacion(const char *nombre_fn, int linea) {
    iniciar_invocacion_simbolo(
        buscar_identificador_semantico(obtener_tabla_simbolos(), nombre_fn),
        NULL,
        NULL,
        false,
        nombre_fn,
        linea
    );
}

static void emitir_copia_atributos_metodo_rec(TablaSimbolos *ts, Simbolo *cls, Simbolo *obj, bool hacia_clase, int linea, Simbolo **visitados, int *cant_vis) {
    if (!ts || !cls || !obj || *cant_vis >= 64) return;
    for (int v = 0; v < *cant_vis; v++) {
        if (visitados[v] == cls) return;
    }
    visitados[(*cant_vis)++] = cls;

    for (int p = 0; p < cls->cant_padres; p++) {
        Simbolo *padre = buscar_clase_por_tipo(ts, cls->clases_padre[p]);
        if (padre) {
            emitir_copia_atributos_metodo_rec(ts, padre, obj, hacia_clase, linea, visitados, cant_vis);
        }
    }
    char ambito_cls[256];
    snprintf(ambito_cls, sizeof(ambito_cls), "%s:%s",
             cls->ambito ? cls->ambito : "main",
             cls->nombre_original ? cls->nombre_original : cls->lexema);
    for (AtributoClase *at = cls->atributos; at != NULL; at = at->siguiente) {
        char *mangled_at = construir_mangled_name(at->nombre, ambito_cls);
        Simbolo *s_attr = buscar_simbolo(ts, mangled_at);
        free(mangled_at);
        if (!s_attr) continue;
        if (hacia_clase) {
            polaca_emitir_simbolo(s_attr, linea);
            polaca_emitir_simbolo(obj, linea);
            polaca_emitir_operador(at->nombre, linea);
            polaca_emitir_operador(".", linea);
            polaca_emitir_operador(":=", linea);
        } else {
            polaca_emitir_simbolo(obj, linea);
            polaca_emitir_operador(at->nombre, linea);
            polaca_emitir_operador(".", linea);
            polaca_emitir_simbolo(s_attr, linea);
            polaca_emitir_operador(":=", linea);
        }
    }
}

static void emitir_copia_atributos_metodo(TablaSimbolos *ts, Simbolo *cls, Simbolo *obj, bool hacia_clase, int linea) {
    Simbolo *visitados[64];
    int cant_vis = 0;
    emitir_copia_atributos_metodo_rec(ts, cls, obj, hacia_clase, linea, visitados, &cant_vis);
}

static void agregar_orden_invocacion(int val) {
    if (tope_invocaciones > 0) {
        Invocacion *inv = &pila_invocaciones[tope_invocaciones - 1];
        if (inv->cant_orden < 16) {
            inv->orden[inv->cant_orden++] = val;
        }
    }
}

static TipoDato finalizar_invocacion_con_orden(void) {
    if (tope_invocaciones <= 0) return TIPO_NO_ASIGNADO;
    Invocacion inv = pila_invocaciones[--tope_invocaciones];
    Simbolo *fn = inv.fn_simbolo;
    TipoDato tipo_ret = TIPO_NO_ASIGNADO;

    if (!fn) {
        if (!inv.error_ya_reportado) {
            registrar_error(
                ETAPA_SEMANTICO,
                inv.linea,
                "Función o método '%s' no declarado o fuera de alcance.",
                inv.nombre_fn ? inv.nombre_fn : "?"
            );
        }
    } else if (fn->uso != USO_FUNCION) {
        registrar_error(
            ETAPA_SEMANTICO,
            inv.linea,
            "El identificador '%s' no es una función invocable.",
            inv.nombre_fn ? inv.nombre_fn : "?"
        );
        fn = NULL;
    } else {
        tipo_ret = (fn->tipo_retorno != TIPO_NO_ASIGNADO) ? fn->tipo_retorno : fn->tipo;
        if (inv.cant_orden != fn->cant_parametros) {
            registrar_error(
                ETAPA_SEMANTICO,
                inv.linea,
                "El número de valores en el orden de evaluación (%d) no coincide con la cantidad de parámetros formales (%d) de '%s'.",
                inv.cant_orden,
                fn->cant_parametros,
                inv.nombre_fn
            );
        }
        if (inv.cant_args != fn->cant_parametros) {
            registrar_error(
                ETAPA_SEMANTICO,
                inv.linea,
                "Cantidad de parámetros reales (%d) no coincide con los parámetros formales (%d) de '%s'.",
                inv.cant_args,
                fn->cant_parametros,
                inv.nombre_fn
            );
        }
    }

    bool orden_usado[16];
    memset(orden_usado, 0, sizeof(orden_usado));

    for (int k = 0; k < inv.cant_orden; k++) {
        int idx = inv.orden[k] - 1;
        if (idx < 0 || (fn && idx >= fn->cant_parametros)) {
            registrar_error(
                ETAPA_SEMANTICO,
                inv.linea,
                "Índice de orden de evaluación %d fuera de rango [1..%d] en llamada a '%s'.",
                inv.orden[k],
                fn ? fn->cant_parametros : inv.cant_args,
                inv.nombre_fn
            );
            continue;
        }
        if (idx < 16) {
            if (orden_usado[idx]) {
                registrar_error(
                    ETAPA_SEMANTICO,
                    inv.linea,
                    "Índice de orden de evaluación %d duplicado en llamada a '%s'.",
                    inv.orden[k],
                    inv.nombre_fn
                );
                continue;
            }
            orden_usado[idx] = true;
        }

        Simbolo *s_formal = NULL;
        if (fn != NULL) {
            ParametroFormal *pf = fn->parametros;
            for (int p = 0; p < idx && pf != NULL; p++) {
                pf = pf->siguiente;
            }
            if (pf != NULL) {
                if (pf->es_comptime) {
                    if (idx < inv.cant_args && !inv.args_comptime[idx]) {
                        registrar_error(
                            ETAPA_SEMANTICO,
                            inv.linea,
                            "El parámetro formal '%s' de '%s' es COMPTIME y no puede recibir una expresión no determinable en tiempo de compilación.",
                            pf->nombre,
                            inv.nombre_fn
                        );
                    }
                }

                char ambito_fn[256];
                snprintf(ambito_fn, sizeof(ambito_fn), "%s:%s",
                         fn->ambito ? fn->ambito : "main",
                         fn->nombre_original ? fn->nombre_original : fn->lexema);
                char *mangled_p = construir_mangled_name(pf->nombre, ambito_fn);
                s_formal = buscar_simbolo(obtener_tabla_simbolos(), mangled_p);
                free(mangled_p);
            }
        }

        if (s_formal != NULL) {
            polaca_emitir_simbolo(s_formal, inv.linea);
        }

        if (idx < inv.cant_args && inv.args_polaca[idx] != NULL) {
            Polaca *p_arg = inv.args_polaca[idx];
            for (int e = 0; e < p_arg->tam; e++) {
                if (p_arg->elementos[e].tipo == POLACA_TIPO_SIMBOLO) {
                    polaca_emitir_simbolo(p_arg->elementos[e].simbolo, p_arg->elementos[e].linea);
                } else if (p_arg->elementos[e].tipo == POLACA_TIPO_OPERADOR) {
                    polaca_emitir_operador(p_arg->elementos[e].operador, p_arg->elementos[e].linea);
                } else if (p_arg->elementos[e].tipo == POLACA_TIPO_DESTINO) {
                    int c = polaca_emitir_celda_vacia(p_arg->elementos[e].linea);
                    polaca_poner_destino(c, p_arg->elementos[e].celda_destino);
                }
            }
        }

        if (s_formal != NULL) {
            polaca_emitir_operador(":=", inv.linea);
        }
    }

    Simbolo *cls_copia = NULL;
    if (fn != NULL && inv.obj_receptor != NULL) {
        if (inv.cls_metodo != NULL) {
            cls_copia = inv.cls_metodo;
        } else if (inv.obj_receptor->tipo_clase != NULL) {
            cls_copia = buscar_clase_por_tipo(obtener_tabla_simbolos(), inv.obj_receptor->tipo_clase);
        }
    }

    if (cls_copia != NULL) {
        emitir_copia_atributos_metodo(obtener_tabla_simbolos(), cls_copia, inv.obj_receptor, true, inv.linea);
    }

    if (fn != NULL) {
        polaca_emitir_simbolo(fn, inv.linea);
    }
    polaca_emitir_operador("CALL", inv.linea);

    if (cls_copia != NULL) {
        emitir_copia_atributos_metodo(obtener_tabla_simbolos(), cls_copia, inv.obj_receptor, false, inv.linea);
    }

    if (inv.nombre_fn) free(inv.nombre_fn);
    return tipo_ret;
}

static Simbolo *clase_actual_declaracion = NULL;
static int fn_depth_en_clase = 0;
static char *lista_padres_declarados[16];
static int cant_padres_declarados = 0;
static int anidamiento_control_no_comptime = 0;
static bool ultima_condicion_comptime = false;
static bool ultima_condicion_valor = true;

typedef struct {
    bool es_comptime;
    bool valor_cond;
    bool en_else;
} EstadoIfComptime;

static EstadoIfComptime pila_if_comptime[32];
static int tope_if_comptime = 0;

static bool rama_comptime_activa(void) {
    for (int i = 0; i < tope_if_comptime; i++) {
        if (pila_if_comptime[i].es_comptime) {
            bool activa = pila_if_comptime[i].en_else ? !pila_if_comptime[i].valor_cond : pila_if_comptime[i].valor_cond;
            if (!activa) return false;
        }
    }
    return true;
}

static void emitir_valor_comptime_o_simbolo(Simbolo *s, int linea);

static void registrar_padres_clase(Simbolo *cls, int linea) {
    if (cls == NULL || cant_padres_declarados <= 0) {
        for (int p = 0; p < cant_padres_declarados; p++) {
            free(lista_padres_declarados[p]);
            lista_padres_declarados[p] = NULL;
        }
        cant_padres_declarados = 0;
        return;
    }

    if (cls->cant_padres > 0) {
        registrar_error(
            ETAPA_SEMANTICO,
            linea,
            "Cláusula EXTENDS duplicada en la clase '%s'.",
            cls->nombre_original ? cls->nombre_original : cls->lexema
        );
        for (int p = 0; p < cant_padres_declarados; p++) {
            free(lista_padres_declarados[p]);
            lista_padres_declarados[p] = NULL;
        }
        cant_padres_declarados = 0;
        return;
    }

    TablaSimbolos *ts = obtener_tabla_simbolos();
    cls->clases_padre = malloc(cant_padres_declarados * sizeof(char *));
    cls->cant_padres = 0;
    for (int p = 0; p < cant_padres_declarados; p++) {
        Simbolo *padre = buscar_identificador_semantico(ts, lista_padres_declarados[p]);
        if (!padre || padre->uso != USO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, linea, "La clase base '%s' no está declarada o no es una clase válida.", lista_padres_declarados[p]);
        } else if (padre == cls || clase_hereda_de(ts, padre, cls)) {
            registrar_error(
                ETAPA_SEMANTICO,
                linea,
                "Herencia cíclica detectada: la clase '%s' no puede heredar de '%s'.",
                cls->nombre_original ? cls->nombre_original : cls->lexema,
                lista_padres_declarados[p]
            );
        } else {
            cls->clases_padre[cls->cant_padres++] = strdup(padre->lexema);
        }
        free(lista_padres_declarados[p]);
        lista_padres_declarados[p] = NULL;
    }
    cant_padres_declarados = 0;
}

static void validar_compatibilidad_asignacion(Simbolo *dest, TipoDato tipo_expr, bool es_comptime, long val_int, double val_float, int linea) {
    if (!dest) return;

    if (dest->uso == USO_VARIABLE_COMPTIME) {
        if (!es_comptime) {
            registrar_error(
                ETAPA_SEMANTICO,
                linea,
                "No se puede asignar una expresión no determinable en tiempo de compilación a la variable COMPTIME '%s'.",
                dest->nombre_original ? dest->nombre_original : dest->lexema
            );
        } else if (anidamiento_control_no_comptime > 0) {
            registrar_error(
                ETAPA_SEMANTICO,
                linea,
                "No se puede modificar la variable COMPTIME '%s' dentro de un contexto de control no determinable en tiempo de compilación.",
                dest->nombre_original ? dest->nombre_original : dest->lexema
            );
        } else if (rama_comptime_activa()) {
            dest->valor_comptime_valido = true;
            dest->valor_int = val_int;
            dest->valor_float = val_float;
        }
    }

    if (dest->tipo != TIPO_NO_ASIGNADO && tipo_expr != TIPO_NO_ASIGNADO) {
        if (dest->tipo == TIPO_CLASE && tipo_expr != TIPO_CLASE) {
            registrar_error(
                ETAPA_SEMANTICO,
                linea,
                "Incompatibilidad de tipos en asignación: no se puede asignar '%s' a un objeto.",
                tipo_dato_a_string(tipo_expr)
            );
        } else if (dest->tipo != TIPO_CLASE && tipo_expr == TIPO_CLASE) {
            registrar_error(
                ETAPA_SEMANTICO,
                linea,
                "Incompatibilidad de tipos en asignación: no se puede asignar un objeto a '%s'.",
                tipo_dato_a_string(dest->tipo)
            );
        } else if (dest->tipo == TIPO_SINGLEF && tipo_expr == TIPO_INTEGER) {
            registrar_error(
                ETAPA_SEMANTICO,
                linea,
                "Incompatibilidad de tipos en asignación: no se puede asignar INTEGER a SINGLEF sin conversión explícita TOSF."
            );
        } else if (dest->tipo == TIPO_INTEGER && tipo_expr == TIPO_SINGLEF) {
            registrar_error(
                ETAPA_SEMANTICO,
                linea,
                "Incompatibilidad de tipos en asignación: no se puede asignar SINGLEF a INTEGER."
            );
        }
    }
}

static void validar_asignacion_completa(Simbolo *dest, InfoExpr expr, int linea) {
    if (!dest) return;
    validar_compatibilidad_asignacion(dest, expr.tipo, expr.es_comptime, expr.val_int, expr.val_float, linea);

    if (dest->uso == USO_OBJETO && dest->tipo == TIPO_CLASE && expr.tipo == TIPO_CLASE) {
        Simbolo *orig = expr.simbolo_ref;
        if (orig != NULL && orig->uso == USO_OBJETO && dest->tipo_clase && orig->tipo_clase) {
            if (strcmp(dest->tipo_clase, orig->tipo_clase) != 0) {
                Simbolo *cls_dest = buscar_clase_por_tipo(obtener_tabla_simbolos(), dest->tipo_clase);
                Simbolo *cls_orig = buscar_clase_por_tipo(obtener_tabla_simbolos(), orig->tipo_clase);
                if (!cls_dest || !cls_orig || !cls_dest->codigo_clase || !cls_orig->codigo_clase ||
                    strcmp(cls_dest->codigo_clase, cls_orig->codigo_clase) != 0) {
                    registrar_error(
                        ETAPA_SEMANTICO,
                        linea,
                        "Asignación no permitida: el objeto '%s' (clase '%s') y el objeto '%s' (clase '%s') no poseen el mismo código de clase.",
                        dest->nombre_original ? dest->nombre_original : dest->lexema,
                        cls_dest && cls_dest->nombre_original ? cls_dest->nombre_original : dest->tipo_clase,
                        orig->nombre_original ? orig->nombre_original : orig->lexema,
                        cls_orig && cls_orig->nombre_original ? cls_orig->nombre_original : orig->tipo_clase
                    );
                }
            }
        }
    }
}
#ifdef YYSTYPE
#undef  YYSTYPE_IS_DECLARED
#define YYSTYPE_IS_DECLARED 1
#endif
#ifndef YYSTYPE_IS_DECLARED
#define YYSTYPE_IS_DECLARED 1
#line 477 "src/gramatica.y"
typedef union YYSTYPE {
    struct Simbolo *simbolo;
    int val_int;
    int tipo_dato;
    const char *cadena;
    InfoExpr info_expr;
} YYSTYPE;
#endif /* !YYSTYPE_IS_DECLARED */
#line 513 "y.tab.c"

/* compatibility with bison */
#ifdef YYPARSE_PARAM
/* compatibility with FreeBSD */
# ifdef YYPARSE_PARAM_TYPE
#  define YYPARSE_DECL() yyparse(YYPARSE_PARAM_TYPE YYPARSE_PARAM)
# else
#  define YYPARSE_DECL() yyparse(void *YYPARSE_PARAM)
# endif
#else
# define YYPARSE_DECL() yyparse(void)
#endif

/* Parameters sent to lex. */
#ifdef YYLEX_PARAM
# define YYLEX_DECL() yylex(void *YYLEX_PARAM)
# define YYLEX yylex(YYLEX_PARAM)
#else
# define YYLEX_DECL() yylex(void)
# define YYLEX yylex()
#endif

#if !(defined(yylex) || defined(YYSTATE))
int YYLEX_DECL();
#endif

/* Parameters sent to yyerror. */
#ifndef YYERROR_DECL
#define YYERROR_DECL() yyerror(const char *s)
#endif
#ifndef YYERROR_CALL
#define YYERROR_CALL(msg) yyerror(msg)
#endif

extern int YYPARSE_DECL();

#define ID 257
#define CTE 258
#define CTE_FLOAT 259
#define MULT_STRING 260
#define ASSIGN 261
#define GE 262
#define LE 263
#define EQ 264
#define NE 265
#define OUT_OF_RANGE 266
#define ERROR_LEXICO 267
#define IF 268
#define ELSE 269
#define END_IF 270
#define BEGIN 271
#define END 272
#define POUT 273
#define RET 274
#define CLASS 275
#define FUNCTION 276
#define INTEGER 277
#define SINGLEF 278
#define FROM 279
#define TO 280
#define BY 281
#define REPEAT 282
#define COMPTIME 283
#define TOSF 284
#define EXTENDS 285
#define YYERRCODE 256
typedef int YYINT;
static const YYINT yylhs[] = {                           -1,
    0,    0,    0,    0,   12,   12,   15,   15,   16,   16,
   16,   16,   16,   21,   21,    1,    1,   17,   22,   22,
   20,   18,   18,   18,   18,   23,   25,   24,   24,   24,
   26,   26,   26,   28,   19,   27,   27,   31,   31,   29,
   29,   29,   30,   30,   32,   32,   32,   33,   13,   13,
   14,   14,   14,   14,   34,   34,   34,   34,   34,   39,
   39,   35,   35,    6,    6,    6,   38,   38,   38,   38,
    7,    7,    7,    7,    7,    8,    8,    8,    8,    8,
    9,   40,    9,   10,   10,   10,   10,   10,   10,   10,
    2,    2,   41,    3,    3,   44,   43,   43,   45,   45,
   45,   45,   42,   47,   47,   48,   49,   11,   50,   11,
   46,   46,    5,    5,    5,    5,    5,    5,    5,    5,
    5,   36,   36,   36,   36,   51,   53,   53,   55,   52,
   52,   37,   58,   58,   59,   56,   56,   56,   56,   56,
   56,   56,   57,   60,   60,   54,    4,    4,    4,    4,
    4,    4,
};
static const YYINT yylen[] = {                            2,
    4,    3,    4,    3,    1,    0,    2,    1,    2,    2,
    2,    2,    2,    3,    2,    1,    1,    2,    3,    1,
    2,    5,    4,    8,    7,    4,    3,    3,    2,    1,
    2,    3,    1,    0,    7,    1,    0,    3,    1,    1,
    3,    2,    2,    1,    2,    2,    2,    2,    3,    3,
    3,    2,    3,    2,    1,    1,    1,    1,    1,    4,
    3,    3,    3,    1,    3,    4,    4,    4,    3,    2,
    3,    3,    3,    3,    1,    3,    3,    3,    3,    1,
    1,    0,    6,    1,    3,    4,    1,    1,    4,    1,
    4,    3,    2,    4,    3,    4,    3,    3,    3,    3,
    1,    1,    1,    3,    1,    2,    0,    1,    0,    4,
    1,    1,    1,    1,    2,    2,    2,    2,    1,    2,
    2,    3,    3,    5,    5,    4,    3,    1,    1,    1,
    2,    3,    1,    1,    2,    8,    3,    7,    5,    3,
    2,    4,    1,    1,    1,    3,    1,    1,    1,    1,
    1,    1,
};
static const YYINT yydefred[] = {                         0,
    0,    0,   16,   17,    0,    0,    0,    0,    0,    8,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
   34,   20,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    7,    9,   10,   11,   12,   13,    0,    0,    0,
   30,    0,    0,    0,    0,    0,    0,   27,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,   55,
   56,   57,   58,   59,    0,    0,    0,    0,    4,    0,
   31,    0,    0,   29,    0,    0,    1,   19,   36,    0,
    0,    0,   54,    0,    0,    0,  113,  114,  111,  112,
    0,    0,    0,    0,   87,   88,   90,    0,    0,   80,
   81,  107,  107,  119,    0,   70,    0,    0,    0,  133,
  135,  134,    0,    0,    0,    0,    0,   50,    0,   52,
  130,    0,    0,    0,    0,   49,   32,   28,    0,   23,
   40,    0,    0,    0,    0,   65,    0,   93,    0,    0,
    0,    0,    0,  115,  116,  120,  117,  118,  121,  149,
  150,  151,  152,    0,    0,  147,  148,    0,    0,    0,
    0,    0,  105,    0,    0,    0,    0,   69,    0,   61,
    0,    0,    0,  140,    0,    0,    0,   53,   51,  131,
  123,  129,  128,  122,    0,  144,  145,  132,  143,  137,
   22,   39,   42,    0,    0,    0,    0,    0,   44,    0,
    0,    0,   66,   82,    0,    0,    0,  126,    0,   73,
    0,   74,    0,    0,   78,   76,   79,   77,    0,  107,
    0,    0,  106,    0,    0,   68,   67,   60,  142,    0,
    0,    0,   41,    0,    0,   45,   46,   35,   43,   47,
    0,   25,    0,   96,   86,   89,  125,    0,   91,  104,
    0,   94,  124,    0,  139,    0,  127,   38,   24,    0,
    0,  101,    0,  102,    0,    0,    0,   83,   98,    0,
   97,    0,    0,  138,   99,  100,  136,
};
#if defined(YYDESTRUCT_CALL) || defined(YYSTYPE_TOSTRING)
static const YYINT yystos[] = {                           0,
  257,  275,  277,  278,  283,  287,  288,  299,  302,  303,
  304,  305,  306,  307,  308,  310,  312,  257,  299,  309,
  257,  257,  288,  309,  257,  276,  309,  256,  271,  300,
  257,  303,   59,   59,   59,   59,   59,  283,  288,  311,
  313,  311,  271,  300,   44,  315,  309,   40,  256,  257,
  256,  257,  268,  273,  274,  279,  293,  301,  321,  322,
  323,  324,  325,  326,  338,  343,  346,  301,   59,  288,
  257,   44,   41,  313,   41,  301,   59,  257,  257,  314,
   40,   40,   59,   46,   91,  257,  258,  259,  266,  267,
  284,   40,   43,   45,  289,  290,  292,  294,  295,  296,
  297,  328,  331,  333,  341,  256,   40,   40,  257,  261,
   40,   61,  341,  345,  261,   61,  256,  272,  321,   59,
  300,  321,  339,  282,  341,  272,  257,  313,  299,  300,
  271,  285,  316,  311,   41,  257,  294,   40,   61,   46,
   91,   40,  341,  258,  259,  333,  258,  259,  333,  262,
  263,  264,  265,   43,   45,   60,   62,  291,   42,   47,
  329,  334,  335,  336,  329,   41,  260,   41,  294,   41,
  294,   61,  345,   41,  292,  294,  294,   59,   59,   59,
  256,  269,  270,  340,  342,  300,  321,  344,  347,   41,
  300,  257,  271,  318,  285,  304,  305,  317,  319,  320,
   41,  299,   93,   40,  257,  294,  294,   41,  339,  256,
  295,  256,  295,  294,  256,  296,  256,  296,   41,   44,
  257,  294,  298,   41,  339,   41,   41,   41,  280,  292,
  280,  339,  271,   44,  318,   59,   59,  272,  319,   59,
  299,  300,  327,   40,   93,   41,  340,   91,  330,  335,
   61,  330,  340,  280,  292,  292,  270,  257,  300,  294,
  256,  258,  332,  333,  337,  292,  281,   41,   93,   44,
   93,  294,  281,  292,  258,  333,  292,
};
#endif /* YYDESTRUCT_CALL || YYSTYPE_TOSTRING */
static const YYINT yydgoto[] = {                          6,
    7,   95,   96,  158,   97,   57,   98,   99,  100,  101,
  223,    8,  121,   58,    9,   10,   11,   12,   13,   14,
   15,   20,   16,   40,   17,   41,   80,   46,  133,  198,
  194,  199,  200,  122,   60,   61,   62,   63,   64,  243,
  102,  161,  249,  103,  263,  104,  162,  163,  164,  265,
   65,  123,  184,  105,  185,   66,  188,  114,   67,  189,
};
static const YYINT yysindex[] = {                       -97,
  -78, -239,    0,    0, -152,    0, -238, -221,  -67,    0,
  -23,   44,   60,   64,   82,   51,   51, -204, -183,   17,
    0,    0, -204,   17,   25,  -62,   17,  167,  167,   88,
 -204,    0,    0,    0,    0,    0,    0,  -63, -161,  -31,
    0,  -24,  167,  103,  -99,  -86,   17,    0,  163,  203,
  186,   26,  -34,    1,  235,  -40,  -60,  307,  225,    0,
    0,    0,    0,    0,  321,   11,   33,  345,    0,   48,
    0,   51,  -67,    0, -221,  345,    0,    0,    0, -241,
   51,  257,    0,   62,   33,   -6,    0,    0,    0,    0,
  283,   33,   85,  248,    0,    0,    0,  431,  227,    0,
    0,    0,    0,    0,  285,    0,  -29,  -18,    6,    0,
    0,    0,  294,  332,   33,   33,  281,    0,  299,    0,
    0,  305, -114,  321,  312,    0,    0,    0, -221,    0,
    0, -112,  -65,  -15,  -67,    0,    2,    0,  348,  115,
   33,   33,  165,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,  159,  191,    0,    0,   33,  213,  242,
  357,  355,    0,  123,  363,  321,  364,    0,  562,    0,
  571,  348,   79,    0,  126,  132,  132,    0,    0,    0,
    0,    0,    0,    0,  321,    0,    0,    0,    0,    0,
    0,    0,    0,  -36,  152,  360,  361,  183,    0,  368,
  -67, -221,    0,    0,  390,   23,  604,    0,   -9,    0,
  227,    0,  227,  132,    0,    0,    0,    0,  343,    0,
    3,  132,    0,  343,   -9,    0,    0,    0,    0,  266,
  332,  172,    0,  188,  407,    0,    0,    0,    0,    0,
 -221,    0,   33,    0,    0,    0,    0,  198,    0,    0,
  348,    0,    0,  332,    0,  171,    0,    0,    0,  609,
  366,    0,  -42,    0,   33,  182,  332,    0,    0,  -74,
    0,  132,  332,    0,    0,    0,    0,
};
static const YYINT yyrindex[] = {                      -165,
 -165,    0,    0,    0,    0,    0,    0,    0, -164,    0,
    0,    0,    0,    0,    0,    0,    0,   94,    0,  394,
    0,    0,    0,  414,   94,    0,  418,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,  -13,    0,
    0,    0,    0,  482,    0, -102,  428,    0,    0,    0,
    0,  -54,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0, -165,    0,    0,  494,    0,    0,    0,    0,
    0,  118,    0,    0,    0,   15,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,  105,    0,
    0,    0,    0,    0,    0,    0,    0,    0,  443,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,  214,    0,    0,    0,    0,    0,
    0,    0,    0,    0, -165,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,  454,    0,    0,    0,    0,    0,    0,    0,    0,
    0,  277,    0,    0,    0,  445,  452,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
 -165,    0,    0,    0,   39,    0,    0,    0,    0,    0,
  129,    0,  369,  210,    0,    0,    0,    0,   68,    0,
  524,   99,    0,   92,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,  457,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
  263,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,  232,    0,    0,    0,    0,    0,
};
#if YYBTYACC
static const YYINT yycindex[] = {                         0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,
};
#endif
static const YYINT yygindex[] = {                         0,
  534,    0,    0,    0, -110,    0,  446,  127,  155,    0,
    0,   41,  308,  153,    0,  493, -111, -109,    0,    0,
    0,   95,    0,   -2,    0,   -3,    0,    0,    0,    0,
  322,  320,    0,  484,    0,    0,    0,    0,    0,    0,
    0,  416,  304,    0,    0,  -61,    0,  303,    0,    0,
    0,  -95, -155,   37,    0,    0,    0,  425,    0,    0,
};
#define YYTABLESIZE 711
static const YYINT yytable[] = {                        111,
  116,  270,   93,  175,   94,   92,   64,  234,   93,   73,
   94,  168,   72,   93,   42,   94,   75,   21,   25,   72,
  112,  196,  170,  197,   93,  201,   94,   33,   72,  131,
   33,  146,  149,  138,   28,   33,   74,   26,   74,  140,
  107,   19,  138,  132,  154,  138,  155,  209,  140,   29,
  271,  140,   22,  247,  139,   84,   84,   84,   84,   84,
   45,   84,  230,  251,   48,  154,  172,  155,  128,  253,
  225,   84,   28,   84,   84,   93,   84,   94,  134,   85,
   85,   85,   85,   85,  141,   85,  196,   43,  197,  232,
    6,    5,  113,  141,  203,   71,  141,   85,   85,   24,
   85,   27,   34,  125,   22,    6,    5,   84,   92,   92,
   92,   92,   92,  129,   92,  245,   85,   47,   35,  255,
  256,   93,   36,   94,    3,    4,   92,   92,  143,   92,
   74,   85,   95,   95,   95,   95,   95,   20,   95,  108,
   37,  181,  108,  266,  192,   75,   69,   75,   75,   75,
   95,   95,   20,   95,  182,  183,  274,   78,  193,    1,
   92,   77,  277,   75,   75,   93,   75,   94,   37,   71,
   79,   71,   71,   71,  154,  202,  155,    2,   18,    3,
    4,   68,   37,  275,   95,    5,  264,   71,   71,   31,
   71,   89,   90,   49,   50,   76,    2,   75,    3,    4,
  115,   93,   81,   94,    5,  208,   64,    2,  276,    3,
    4,    3,    4,    3,    4,    5,  109,   87,   88,  195,
  110,   71,   86,   87,   88,   89,   90,   86,   87,   88,
  167,   89,   90,   93,  233,   94,   89,   90,   86,   87,
   88,  241,   82,   91,   83,    3,    4,   89,   90,   91,
  146,   38,    3,    4,   91,   93,  106,   94,   38,  182,
  183,    3,    4,   33,   33,   91,  110,   38,  159,   33,
   84,   84,  110,  160,  108,  110,   84,   84,   84,   84,
  211,  213,   84,  120,   93,   84,   94,   84,   84,   86,
   87,   88,  124,   84,   85,   85,   84,  135,   89,   90,
   85,   85,   85,   85,  127,  109,   85,  109,   93,   85,
   94,   85,   85,  216,  218,   30,   91,   85,  136,  134,
   85,  134,  142,   92,   92,  166,   44,    3,    4,   92,
   92,   92,   92,   38,  174,   92,   87,   88,   92,  178,
   92,   92,  144,  145,   89,   90,   92,   95,   95,   92,
   89,   90,  190,   95,   95,   95,   95,  179,  229,   95,
   75,   75,   95,  180,   95,   95,   75,   75,   75,   75,
   95,  205,   75,   95,   93,   75,   94,   75,   75,  221,
   87,   88,  130,   75,   71,   71,   75,  204,   89,   90,
   71,   71,   71,   71,   26,   26,   71,  219,  220,   71,
   26,   71,   71,  224,  226,  231,   91,   71,  192,   72,
   71,   72,   72,   72,  210,   86,   87,   88,  236,  237,
   28,   52,   51,   52,   89,   90,  240,   72,   72,  244,
   72,  186,   53,  248,   53,   29,  191,   54,   55,   54,
   55,  257,   91,   56,  258,   56,  212,   86,   87,   88,
  234,  267,   21,  261,  238,  262,   89,   90,  269,    3,
    4,   72,  273,   89,   90,  146,  146,  195,  215,   86,
   87,   88,   15,  154,   91,  155,   18,  146,   89,   90,
  146,    2,  146,  146,   84,   84,   14,   84,  146,   84,
  156,  146,  157,    3,  103,  141,   91,  217,   86,   87,
   88,   32,   84,   62,   84,  147,  148,   89,   90,  242,
   63,   59,   59,   89,   90,   48,  235,  239,  165,  109,
  109,  109,  250,   87,   88,   91,   59,  252,  109,  109,
  137,   89,   90,  173,  134,  134,    0,    0,   23,    0,
    0,  119,  134,  134,    0,  254,  109,    0,  259,   39,
   39,  119,  169,  171,    0,    0,  134,    0,    0,  119,
  176,  177,  117,   52,   84,   84,   84,   84,   84,    0,
   84,   70,    0,   39,   53,   39,   28,   52,  118,   54,
   55,    0,    0,    0,    0,   56,  206,  207,   53,   87,
   88,   29,    0,   54,   55,    0,    0,   89,   90,   56,
  117,   52,  227,  214,  154,   39,  155,  187,    0,  222,
    0,  228,   53,  154,   39,  155,  126,   54,   55,    0,
    0,    0,    0,   56,   72,   72,    0,    0,    0,    0,
   72,   72,   72,   72,    0,    0,   72,    0,    0,   72,
    0,   72,   72,    0,  246,    0,  154,   72,  155,  268,
   72,  154,    0,  155,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,   39,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
    0,    0,    0,    0,    0,    0,    0,    0,  260,    0,
    0,    0,  150,  151,  152,  153,    0,    0,    0,    0,
    0,    0,    0,    0,   84,   84,   84,   84,    0,    0,
  272,
};
static const YYINT yycheck[] = {                         40,
   61,   44,   43,  114,   45,   40,   61,   44,   43,   41,
   45,   41,   44,   43,   17,   45,   41,  257,  257,   44,
   61,  133,   41,  133,   43,   41,   45,   41,   44,  271,
   44,   93,   94,   40,  256,   59,   40,  276,   42,   46,
   40,    1,   40,  285,   43,   40,   45,  143,   46,  271,
   93,   46,  257,  209,   61,   41,   42,   43,   44,   45,
   44,   47,  173,   61,   40,   43,   61,   45,   72,  225,
  166,   46,  256,   59,   60,   43,   62,   45,   81,   41,
   42,   43,   44,   45,   91,   47,  198,  271,  198,  185,
  256,  256,   56,   91,   93,  257,   91,   59,   60,    5,
   62,    7,   59,   67,  257,  271,  271,   93,   41,   42,
   43,   44,   45,   73,   47,   93,   91,   23,   59,  230,
  231,   43,   59,   45,  277,  278,   59,   60,   92,   62,
  134,   93,   41,   42,   43,   44,   45,   44,   47,   41,
   59,  256,   44,  254,  257,   41,   59,   43,   44,   45,
   59,   60,   59,   62,  269,  270,  267,  257,  271,  257,
   93,   59,  273,   59,   60,   43,   62,   45,  271,   41,
  257,   43,   44,   45,   43,  135,   45,  275,  257,  277,
  278,   29,  285,  258,   93,  283,  248,   59,   60,  257,
   62,  266,  267,  256,  257,   43,  275,   93,  277,  278,
  261,   43,   40,   45,  283,   41,  261,  275,  270,  277,
  278,  277,  278,  277,  278,  283,  257,  258,  259,  285,
  261,   93,  257,  258,  259,  266,  267,  257,  258,  259,
  260,  266,  267,   43,  271,   45,  266,  267,  257,  258,
  259,  201,   40,  284,   59,  277,  278,  266,  267,  284,
   41,  283,  277,  278,  284,   43,  256,   45,  283,  269,
  270,  277,  278,  277,  278,  284,  261,  283,   42,  283,
  256,  257,   41,   47,   40,   44,  262,  263,  264,  265,
  154,  155,  268,   59,   43,  271,   45,  273,  274,  257,
  258,  259,  282,  279,  256,  257,  282,   41,  266,  267,
  262,  263,  264,  265,  257,   43,  268,   45,   43,  271,
   45,  273,  274,  159,  160,    8,  284,  279,  257,   43,
  282,   45,   40,  256,  257,   41,   19,  277,  278,  262,
  263,  264,  265,  283,   41,  268,  258,  259,  271,   59,
  273,  274,  258,  259,  266,  267,  279,  256,  257,  282,
  266,  267,   41,  262,  263,  264,  265,   59,  280,  268,
  256,  257,  271,   59,  273,  274,  262,  263,  264,  265,
  279,  257,  268,  282,   43,  271,   45,  273,  274,  257,
  258,  259,   75,  279,  256,  257,  282,   40,  266,  267,
  262,  263,  264,  265,  277,  278,  268,   41,   44,  271,
  283,  273,  274,   41,   41,  280,  284,  279,  257,   41,
  282,   43,   44,   45,  256,  257,  258,  259,   59,   59,
  256,  257,  256,  257,  266,  267,   59,   59,   60,   40,
   62,  124,  268,   91,  268,  271,  129,  273,  274,  273,
  274,  270,  284,  279,  257,  279,  256,  257,  258,  259,
   44,  281,   59,  256,  272,  258,  266,  267,   93,  277,
  278,   93,  281,  266,  267,  256,  257,  285,  256,  257,
  258,  259,   59,   43,  284,   45,   59,  268,  266,  267,
  271,    0,  273,  274,   42,   43,   59,   45,  279,   47,
   60,  282,   62,    0,   41,  282,  284,  256,  257,  258,
  259,    9,   60,   59,   62,  258,  259,  266,  267,  202,
   59,   28,   29,  266,  267,   59,  195,  198,  103,  257,
  258,  259,  220,  258,  259,  284,   43,  224,  266,  267,
   85,  266,  267,  109,  258,  259,   -1,   -1,    5,   -1,
   -1,   58,  266,  267,   -1,  280,  284,   -1,  241,   16,
   17,   68,  107,  108,   -1,   -1,  280,   -1,   -1,   76,
  115,  116,  256,  257,   41,   42,   43,   44,   45,   -1,
   47,   38,   -1,   40,  268,   42,  256,  257,  272,  273,
  274,   -1,   -1,   -1,   -1,  279,  141,  142,  268,  258,
  259,  271,   -1,  273,  274,   -1,   -1,  266,  267,  279,
  256,  257,   41,  158,   43,   72,   45,  124,   -1,  164,
   -1,   41,  268,   43,   81,   45,  272,  273,  274,   -1,
   -1,   -1,   -1,  279,  256,  257,   -1,   -1,   -1,   -1,
  262,  263,  264,  265,   -1,   -1,  268,   -1,   -1,  271,
   -1,  273,  274,   -1,   41,   -1,   43,  279,   45,   41,
  282,   43,   -1,   45,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,  134,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,  243,   -1,
   -1,   -1,  262,  263,  264,  265,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,  262,  263,  264,  265,   -1,   -1,
  265,
};
#if YYBTYACC
static const YYINT yyctable[] = {                        -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,   -1,
};
#endif
#define YYFINAL 6
#ifndef YYDEBUG
#define YYDEBUG 0
#endif
#define YYMAXTOKEN 285
#define YYUNDFTOKEN 348
#define YYTRANSLATE(a) ((a) > YYMAXTOKEN ? YYUNDFTOKEN : (a))
#if YYDEBUG
static const char *const yyname[] = {

"$end",0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
0,0,0,"'('","')'","'*'","'+'","','","'-'","'.'","'/'",0,0,0,0,0,0,0,0,0,0,0,
"';'","'<'","'='","'>'",0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
"'['",0,"']'",0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
0,0,0,0,0,0,0,0,0,"error","ID","CTE","CTE_FLOAT","MULT_STRING","ASSIGN","GE",
"LE","EQ","NE","OUT_OF_RANGE","ERROR_LEXICO","IF","ELSE","END_IF","BEGIN","END",
"POUT","RET","CLASS","FUNCTION","INTEGER","SINGLEF","FROM","TO","BY","REPEAT",
"COMPTIME","TOSF","EXTENDS","$accept","programa","tipo_dato",
"llamada_con_orden","llamada_metodo_con_orden","operador_relacional",
"constante_con_signo","destino_asignacion","expresion_aritmetica","termino",
"operando","operando_base","parametro_real","bloque_declarativo",
"bloque_ejecutable","lista_ejecutables","lista_declaraciones","declaracion",
"declaracion_variable","declaracion_funcion","declaracion_clase",
"declaracion_objeto","declaracion_comptime","lista_variables",
"encabezado_funcion","lista_parametros","encabezado_funcion_sin_kw","parametro",
"codigo_clase","$$1","encabezado_clase","miembros_clase","lista_clase",
"miembro","sentencia_extends","sentencia","asignacion","if_sentencia",
"iteracion","impresion","sentencia_retorno","$$2","llamada_encabezado",
"parametros_reales","orden_evaluacion","llamada_metodo_encabezado",
"lista_enteros","constante_invalida","lista_parametros_reales",
"parametro_real_item","iniciar_parametro","$$3","if_encabezado","bloque_if",
"fin_if","condicion","else_encabezado","encabezado_iteracion",
"cuerpo_iteracion","asignador_from","from_cond_inicio","bloque_o_sentencia",
"illegal-symbol",
};
static const char *const yyrule[] = {
"$accept : programa",
"programa : ID bloque_declarativo bloque_ejecutable ';'",
"programa : ID bloque_declarativo bloque_ejecutable",
"programa : ID bloque_declarativo BEGIN lista_ejecutables",
"programa : bloque_declarativo bloque_ejecutable ';'",
"bloque_declarativo : lista_declaraciones",
"bloque_declarativo :",
"lista_declaraciones : lista_declaraciones declaracion",
"lista_declaraciones : declaracion",
"declaracion : declaracion_variable ';'",
"declaracion : declaracion_funcion ';'",
"declaracion : declaracion_clase ';'",
"declaracion : declaracion_objeto ';'",
"declaracion : declaracion_comptime ';'",
"declaracion_comptime : COMPTIME tipo_dato lista_variables",
"declaracion_comptime : COMPTIME lista_variables",
"tipo_dato : INTEGER",
"tipo_dato : SINGLEF",
"declaracion_variable : tipo_dato lista_variables",
"lista_variables : lista_variables ',' ID",
"lista_variables : ID",
"declaracion_objeto : ID lista_variables",
"declaracion_funcion : encabezado_funcion lista_parametros ')' bloque_declarativo bloque_ejecutable",
"declaracion_funcion : encabezado_funcion_sin_kw lista_parametros ')' bloque_ejecutable",
"declaracion_funcion : tipo_dato FUNCTION error '(' lista_parametros ')' bloque_declarativo bloque_ejecutable",
"declaracion_funcion : tipo_dato FUNCTION ID '(' ')' bloque_declarativo bloque_ejecutable",
"encabezado_funcion : tipo_dato FUNCTION ID '('",
"encabezado_funcion_sin_kw : tipo_dato ID '('",
"lista_parametros : lista_parametros ',' parametro",
"lista_parametros : lista_parametros parametro",
"lista_parametros : parametro",
"parametro : tipo_dato ID",
"parametro : COMPTIME tipo_dato ID",
"parametro : tipo_dato",
"$$1 :",
"declaracion_clase : CLASS ID $$1 codigo_clase encabezado_clase miembros_clase END",
"codigo_clase : ID",
"codigo_clase :",
"lista_clase : lista_clase ',' ID",
"lista_clase : ID",
"encabezado_clase : BEGIN",
"encabezado_clase : EXTENDS lista_clase BEGIN",
"encabezado_clase : EXTENDS BEGIN",
"miembros_clase : miembros_clase miembro",
"miembros_clase : miembro",
"miembro : declaracion_variable ';'",
"miembro : declaracion_funcion ';'",
"miembro : sentencia_extends ';'",
"sentencia_extends : EXTENDS lista_clase",
"bloque_ejecutable : BEGIN lista_ejecutables END",
"bloque_ejecutable : error lista_ejecutables END",
"lista_ejecutables : lista_ejecutables sentencia ';'",
"lista_ejecutables : sentencia ';'",
"lista_ejecutables : lista_ejecutables error ';'",
"lista_ejecutables : error ';'",
"sentencia : asignacion",
"sentencia : if_sentencia",
"sentencia : iteracion",
"sentencia : impresion",
"sentencia : sentencia_retorno",
"sentencia_retorno : RET '(' expresion_aritmetica ')'",
"sentencia_retorno : RET '(' ')'",
"asignacion : destino_asignacion ASSIGN expresion_aritmetica",
"asignacion : destino_asignacion '=' expresion_aritmetica",
"destino_asignacion : ID",
"destino_asignacion : ID '.' ID",
"destino_asignacion : ID '[' expresion_aritmetica ']'",
"impresion : POUT '(' expresion_aritmetica ')'",
"impresion : POUT '(' MULT_STRING ')'",
"impresion : POUT '(' ')'",
"impresion : POUT error",
"expresion_aritmetica : expresion_aritmetica '+' termino",
"expresion_aritmetica : expresion_aritmetica '-' termino",
"expresion_aritmetica : expresion_aritmetica '+' error",
"expresion_aritmetica : expresion_aritmetica '-' error",
"expresion_aritmetica : termino",
"termino : termino '*' operando",
"termino : termino '/' operando",
"termino : termino '*' error",
"termino : termino '/' error",
"termino : operando",
"operando : operando_base",
"$$2 :",
"operando : ID '=' '(' $$2 expresion_aritmetica ')'",
"operando_base : ID",
"operando_base : ID '.' ID",
"operando_base : ID '[' expresion_aritmetica ']'",
"operando_base : llamada_con_orden",
"operando_base : llamada_metodo_con_orden",
"operando_base : TOSF '(' expresion_aritmetica ')'",
"operando_base : constante_con_signo",
"llamada_con_orden : llamada_encabezado parametros_reales ')' orden_evaluacion",
"llamada_con_orden : llamada_encabezado parametros_reales ')'",
"llamada_encabezado : ID '('",
"llamada_metodo_con_orden : llamada_metodo_encabezado parametros_reales ')' orden_evaluacion",
"llamada_metodo_con_orden : llamada_metodo_encabezado parametros_reales ')'",
"llamada_metodo_encabezado : ID '.' ID '('",
"orden_evaluacion : '[' lista_enteros ']'",
"orden_evaluacion : '[' error ']'",
"lista_enteros : lista_enteros ',' CTE",
"lista_enteros : lista_enteros ',' constante_invalida",
"lista_enteros : CTE",
"lista_enteros : constante_invalida",
"parametros_reales : lista_parametros_reales",
"lista_parametros_reales : lista_parametros_reales ',' parametro_real_item",
"lista_parametros_reales : parametro_real_item",
"parametro_real_item : iniciar_parametro parametro_real",
"iniciar_parametro :",
"parametro_real : expresion_aritmetica",
"$$3 :",
"parametro_real : ID '=' $$3 expresion_aritmetica",
"constante_invalida : OUT_OF_RANGE",
"constante_invalida : ERROR_LEXICO",
"constante_con_signo : CTE",
"constante_con_signo : CTE_FLOAT",
"constante_con_signo : '+' CTE",
"constante_con_signo : '+' CTE_FLOAT",
"constante_con_signo : '-' CTE",
"constante_con_signo : '-' CTE_FLOAT",
"constante_con_signo : constante_invalida",
"constante_con_signo : '+' constante_invalida",
"constante_con_signo : '-' constante_invalida",
"if_sentencia : if_encabezado bloque_if fin_if",
"if_sentencia : if_encabezado bloque_if error",
"if_sentencia : IF condicion ')' bloque_if fin_if",
"if_sentencia : IF '(' condicion bloque_if fin_if",
"if_encabezado : IF '(' condicion ')'",
"fin_if : else_encabezado bloque_if END_IF",
"fin_if : END_IF",
"else_encabezado : ELSE",
"bloque_if : bloque_ejecutable",
"bloque_if : sentencia ';'",
"iteracion : encabezado_iteracion REPEAT cuerpo_iteracion",
"asignador_from : ASSIGN",
"asignador_from : '='",
"from_cond_inicio : FROM '('",
"encabezado_iteracion : FROM ID asignador_from constante_con_signo TO constante_con_signo BY constante_con_signo",
"encabezado_iteracion : from_cond_inicio condicion ')'",
"encabezado_iteracion : FROM asignador_from constante_con_signo TO constante_con_signo BY constante_con_signo",
"encabezado_iteracion : FROM ID asignador_from constante_con_signo constante_con_signo",
"encabezado_iteracion : FROM condicion ')'",
"encabezado_iteracion : from_cond_inicio condicion",
"encabezado_iteracion : FROM ID asignador_from TO",
"cuerpo_iteracion : bloque_o_sentencia",
"bloque_o_sentencia : bloque_ejecutable",
"bloque_o_sentencia : sentencia",
"condicion : expresion_aritmetica operador_relacional expresion_aritmetica",
"operador_relacional : '<'",
"operador_relacional : '>'",
"operador_relacional : GE",
"operador_relacional : LE",
"operador_relacional : EQ",
"operador_relacional : NE",

};
#endif

#if YYDEBUG
int      yydebug;
#endif

int      yyerrflag;
int      yychar;
YYSTYPE  yyval;
YYSTYPE  yylval;
int      yynerrs;

#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
YYLTYPE  yyloc; /* position returned by actions */
YYLTYPE  yylloc; /* position from the lexer */
#endif

#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
#ifndef YYLLOC_DEFAULT
#define YYLLOC_DEFAULT(loc, rhs, n) \
do \
{ \
    if (n == 0) \
    { \
        (loc).first_line   = YYRHSLOC(rhs, 0).last_line; \
        (loc).first_column = YYRHSLOC(rhs, 0).last_column; \
        (loc).last_line    = YYRHSLOC(rhs, 0).last_line; \
        (loc).last_column  = YYRHSLOC(rhs, 0).last_column; \
    } \
    else \
    { \
        (loc).first_line   = YYRHSLOC(rhs, 1).first_line; \
        (loc).first_column = YYRHSLOC(rhs, 1).first_column; \
        (loc).last_line    = YYRHSLOC(rhs, n).last_line; \
        (loc).last_column  = YYRHSLOC(rhs, n).last_column; \
    } \
} while (0)
#endif /* YYLLOC_DEFAULT */
#endif /* defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED) */
#if YYBTYACC

#ifndef YYLVQUEUEGROWTH
#define YYLVQUEUEGROWTH 32
#endif
#endif /* YYBTYACC */

/* define the initial stack-sizes */
#ifdef YYSTACKSIZE
#undef YYMAXDEPTH
#define YYMAXDEPTH  YYSTACKSIZE
#else
#ifdef YYMAXDEPTH
#define YYSTACKSIZE YYMAXDEPTH
#else
#define YYSTACKSIZE 10000
#define YYMAXDEPTH  10000
#endif
#endif

#ifndef YYINITSTACKSIZE
#define YYINITSTACKSIZE 200
#endif

typedef struct {
    unsigned stacksize;
    YYINT    *s_base;
    YYINT    *s_mark;
    YYINT    *s_last;
    YYSTYPE  *l_base;
    YYSTYPE  *l_mark;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
    YYLTYPE  *p_base;
    YYLTYPE  *p_mark;
#endif
} YYSTACKDATA;
#if YYBTYACC

struct YYParseState_s
{
    struct YYParseState_s *save;    /* Previously saved parser state */
    YYSTACKDATA            yystack; /* saved parser stack */
    int                    state;   /* saved parser state */
    int                    errflag; /* saved error recovery status */
    int                    lexeme;  /* saved index of the conflict lexeme in the lexical queue */
    YYINT                  ctry;    /* saved index in yyctable[] for this conflict */
};
typedef struct YYParseState_s YYParseState;
#endif /* YYBTYACC */
/* variables for the parser stack */
static YYSTACKDATA yystack;
#if YYBTYACC

/* Current parser state */
static YYParseState *yyps = 0;

/* yypath != NULL: do the full parse, starting at *yypath parser state. */
static YYParseState *yypath = 0;

/* Base of the lexical value queue */
static YYSTYPE *yylvals = 0;

/* Current position at lexical value queue */
static YYSTYPE *yylvp = 0;

/* End position of lexical value queue */
static YYSTYPE *yylve = 0;

/* The last allocated position at the lexical value queue */
static YYSTYPE *yylvlim = 0;

#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
/* Base of the lexical position queue */
static YYLTYPE *yylpsns = 0;

/* Current position at lexical position queue */
static YYLTYPE *yylpp = 0;

/* End position of lexical position queue */
static YYLTYPE *yylpe = 0;

/* The last allocated position at the lexical position queue */
static YYLTYPE *yylplim = 0;
#endif

/* Current position at lexical token queue */
static YYINT  *yylexp = 0;

static YYINT  *yylexemes = 0;
#endif /* YYBTYACC */
#line 1859 "src/gramatica.y"

static void emitir_valor_comptime_o_simbolo(Simbolo *s, int linea) {
    if (s != NULL && s->uso == USO_VARIABLE_COMPTIME && s->valor_comptime_valido) {
        char buf_cte[64];
        if (s->tipo == TIPO_SINGLEF) {
            snprintf(buf_cte, sizeof(buf_cte), "%g", s->valor_float);
            Simbolo *c_sym = insertar_simbolo(obtener_tabla_simbolos(), buf_cte, CTE_FLOAT);
            if (c_sym) {
                c_sym->tipo = TIPO_SINGLEF;
                c_sym->uso = USO_CONSTANTE;
            }
            polaca_emitir_simbolo(c_sym ? c_sym : s, linea);
        } else {
            snprintf(buf_cte, sizeof(buf_cte), "%ld$i", s->valor_int);
            Simbolo *c_sym = insertar_simbolo(obtener_tabla_simbolos(), buf_cte, CTE);
            if (c_sym) {
                c_sym->tipo = TIPO_INTEGER;
                c_sym->uso = USO_CONSTANTE;
            }
            polaca_emitir_simbolo(c_sym ? c_sym : s, linea);
        }
    } else {
        polaca_emitir_simbolo(s, linea);
    }
}

void yyerror(const char *s) {
    if (strncmp(s, "syntax error", 12) == 0) {
        return; 
    }

    if (strstr(s, "Sentencia mal formada") != NULL) {
        cant_errores++; 
        registrar_error(ETAPA_SINTACTICO, yylineno, "Sentencia inválida.");
        return;
    }

    cant_errores++;
    const char *mensaje = (strncmp(s, "Error: ", 7) == 0) ? s + 7 : s;
    registrar_error(ETAPA_SINTACTICO, yylineno, "%s", mensaje);
}
#line 1376 "y.tab.c"

/* For use in generated program */
#define yydepth (int)(yystack.s_mark - yystack.s_base)
#if YYBTYACC
#define yytrial (yyps->save)
#endif /* YYBTYACC */

#if YYDEBUG
#include <stdio.h>	/* needed for printf */
#endif

#include <stdlib.h>	/* needed for malloc, etc */
#include <string.h>	/* needed for memset */

/* allocate initial stack or double stack size, up to YYMAXDEPTH */
static int yygrowstack(YYSTACKDATA *data)
{
    int i;
    unsigned newsize;
    YYINT *newss;
    YYSTYPE *newvs;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
    YYLTYPE *newps;
#endif

    if ((newsize = data->stacksize) == 0)
        newsize = YYINITSTACKSIZE;
    else if (newsize >= YYMAXDEPTH)
        return YYENOMEM;
    else if ((newsize *= 2) > YYMAXDEPTH)
        newsize = YYMAXDEPTH;

    i = (int) (data->s_mark - data->s_base);
    newss = (YYINT *)realloc(data->s_base, newsize * sizeof(*newss));
    if (newss == 0)
        return YYENOMEM;

    data->s_base = newss;
    data->s_mark = newss + i;

    newvs = (YYSTYPE *)realloc(data->l_base, newsize * sizeof(*newvs));
    if (newvs == 0)
        return YYENOMEM;

    data->l_base = newvs;
    data->l_mark = newvs + i;

#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
    newps = (YYLTYPE *)realloc(data->p_base, newsize * sizeof(*newps));
    if (newps == 0)
        return YYENOMEM;

    data->p_base = newps;
    data->p_mark = newps + i;
#endif

    data->stacksize = newsize;
    data->s_last = data->s_base + newsize - 1;

#if YYDEBUG
    if (yydebug)
        fprintf(stderr, "%sdebug: stack size increased to %d\n", YYPREFIX, newsize);
#endif
    return 0;
}

#if YYPURE || defined(YY_NO_LEAKS)
static void yyfreestack(YYSTACKDATA *data)
{
    free(data->s_base);
    free(data->l_base);
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
    free(data->p_base);
#endif
    memset(data, 0, sizeof(*data));
}
#else
#define yyfreestack(data) /* nothing */
#endif /* YYPURE || defined(YY_NO_LEAKS) */
#if YYBTYACC

static YYParseState *
yyNewState(unsigned size)
{
    YYParseState *p = (YYParseState *) malloc(sizeof(YYParseState));
    if (p == NULL) return NULL;

    p->yystack.stacksize = size;
    if (size == 0)
    {
        p->yystack.s_base = NULL;
        p->yystack.l_base = NULL;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
        p->yystack.p_base = NULL;
#endif
        return p;
    }
    p->yystack.s_base    = (YYINT *) malloc(size * sizeof(YYINT));
    if (p->yystack.s_base == NULL) return NULL;
    p->yystack.l_base    = (YYSTYPE *) malloc(size * sizeof(YYSTYPE));
    if (p->yystack.l_base == NULL) return NULL;
    memset(p->yystack.l_base, 0, size * sizeof(YYSTYPE));
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
    p->yystack.p_base    = (YYLTYPE *) malloc(size * sizeof(YYLTYPE));
    if (p->yystack.p_base == NULL) return NULL;
    memset(p->yystack.p_base, 0, size * sizeof(YYLTYPE));
#endif

    return p;
}

static void
yyFreeState(YYParseState *p)
{
    yyfreestack(&p->yystack);
    free(p);
}
#endif /* YYBTYACC */

#define YYABORT  goto yyabort
#define YYREJECT goto yyabort
#define YYACCEPT goto yyaccept
#define YYERROR  goto yyerrlab
#if YYBTYACC
#define YYVALID        do { if (yyps->save)            goto yyvalid; } while(0)
#define YYVALID_NESTED do { if (yyps->save && \
                                yyps->save->save == 0) goto yyvalid; } while(0)
#endif /* YYBTYACC */

int
YYPARSE_DECL()
{
    int yym, yyn, yystate, yyresult;
#if YYBTYACC
    int yynewerrflag;
    YYParseState *yyerrctx = NULL;
#endif /* YYBTYACC */
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
    YYLTYPE  yyerror_loc_range[3]; /* position of error start/end (0 unused) */
#endif
#if YYDEBUG
    const char *yys;

    if ((yys = getenv("YYDEBUG")) != 0)
    {
        yyn = *yys;
        if (yyn >= '0' && yyn <= '9')
            yydebug = yyn - '0';
    }
    if (yydebug)
        fprintf(stderr, "%sdebug[<# of symbols on state stack>]\n", YYPREFIX);
#endif
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
    memset(yyerror_loc_range, 0, sizeof(yyerror_loc_range));
#endif

#if YYBTYACC
    yyps = yyNewState(0); if (yyps == 0) goto yyenomem;
    yyps->save = 0;
#endif /* YYBTYACC */
    yym = 0;
    /* yyn is set below */
    yynerrs = 0;
    yyerrflag = 0;
    yychar = YYEMPTY;
    yystate = 0;

#if YYPURE
    memset(&yystack, 0, sizeof(yystack));
#endif

    if (yystack.s_base == NULL && yygrowstack(&yystack) == YYENOMEM) goto yyoverflow;
    yystack.s_mark = yystack.s_base;
    yystack.l_mark = yystack.l_base;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
    yystack.p_mark = yystack.p_base;
#endif
    yystate = 0;
    *yystack.s_mark = 0;

yyloop:
    if ((yyn = yydefred[yystate]) != 0) goto yyreduce;
    if (yychar < 0)
    {
#if YYBTYACC
        do {
        if (yylvp < yylve)
        {
            /* we're currently re-reading tokens */
            yylval = *yylvp++;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
            yylloc = *yylpp++;
#endif
            yychar = *yylexp++;
            break;
        }
        if (yyps->save)
        {
            /* in trial mode; save scanner results for future parse attempts */
            if (yylvp == yylvlim)
            {   /* Enlarge lexical value queue */
                size_t p = (size_t) (yylvp - yylvals);
                size_t s = (size_t) (yylvlim - yylvals);

                s += YYLVQUEUEGROWTH;
                if ((yylexemes = (YYINT *)realloc(yylexemes, s * sizeof(YYINT))) == NULL) goto yyenomem;
                if ((yylvals   = (YYSTYPE *)realloc(yylvals, s * sizeof(YYSTYPE))) == NULL) goto yyenomem;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                if ((yylpsns   = (YYLTYPE *)realloc(yylpsns, s * sizeof(YYLTYPE))) == NULL) goto yyenomem;
#endif
                yylvp   = yylve = yylvals + p;
                yylvlim = yylvals + s;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                yylpp   = yylpe = yylpsns + p;
                yylplim = yylpsns + s;
#endif
                yylexp  = yylexemes + p;
            }
            *yylexp = (YYINT) YYLEX;
            *yylvp++ = yylval;
            yylve++;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
            *yylpp++ = yylloc;
            yylpe++;
#endif
            yychar = *yylexp++;
            break;
        }
        /* normal operation, no conflict encountered */
#endif /* YYBTYACC */
        yychar = YYLEX;
#if YYBTYACC
        } while (0);
#endif /* YYBTYACC */
        if (yychar < 0) yychar = YYEOF;
#if YYDEBUG
        if (yydebug)
        {
            if ((yys = yyname[YYTRANSLATE(yychar)]) == NULL) yys = yyname[YYUNDFTOKEN];
            fprintf(stderr, "%s[%d]: state %d, reading token %d (%s)",
                            YYDEBUGSTR, yydepth, yystate, yychar, yys);
#ifdef YYSTYPE_TOSTRING
#if YYBTYACC
            if (!yytrial)
#endif /* YYBTYACC */
                fprintf(stderr, " <%s>", YYSTYPE_TOSTRING(yychar, yylval));
#endif
            fputc('\n', stderr);
        }
#endif
    }
#if YYBTYACC

    /* Do we have a conflict? */
    if (((yyn = yycindex[yystate]) != 0) && (yyn += yychar) >= 0 &&
        yyn <= YYTABLESIZE && yycheck[yyn] == (YYINT) yychar)
    {
        YYINT ctry;

        if (yypath)
        {
            YYParseState *save;
#if YYDEBUG
            if (yydebug)
                fprintf(stderr, "%s[%d]: CONFLICT in state %d: following successful trial parse\n",
                                YYDEBUGSTR, yydepth, yystate);
#endif
            /* Switch to the next conflict context */
            save = yypath;
            yypath = save->save;
            save->save = NULL;
            ctry = save->ctry;
            if (save->state != yystate) YYABORT;
            yyFreeState(save);

        }
        else
        {

            /* Unresolved conflict - start/continue trial parse */
            YYParseState *save;
#if YYDEBUG
            if (yydebug)
            {
                fprintf(stderr, "%s[%d]: CONFLICT in state %d. ", YYDEBUGSTR, yydepth, yystate);
                if (yyps->save)
                    fputs("ALREADY in conflict, continuing trial parse.\n", stderr);
                else
                    fputs("Starting trial parse.\n", stderr);
            }
#endif
            save                  = yyNewState((unsigned)(yystack.s_mark - yystack.s_base + 1));
            if (save == NULL) goto yyenomem;
            save->save            = yyps->save;
            save->state           = yystate;
            save->errflag         = yyerrflag;
            save->yystack.s_mark  = save->yystack.s_base + (yystack.s_mark - yystack.s_base);
            memcpy (save->yystack.s_base, yystack.s_base, (size_t) (yystack.s_mark - yystack.s_base + 1) * sizeof(YYINT));
            save->yystack.l_mark  = save->yystack.l_base + (yystack.l_mark - yystack.l_base);
            memcpy (save->yystack.l_base, yystack.l_base, (size_t) (yystack.l_mark - yystack.l_base + 1) * sizeof(YYSTYPE));
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
            save->yystack.p_mark  = save->yystack.p_base + (yystack.p_mark - yystack.p_base);
            memcpy (save->yystack.p_base, yystack.p_base, (size_t) (yystack.p_mark - yystack.p_base + 1) * sizeof(YYLTYPE));
#endif
            ctry                  = yytable[yyn];
            if (yyctable[ctry] == -1)
            {
#if YYDEBUG
                if (yydebug && yychar >= YYEOF)
                    fprintf(stderr, "%s[%d]: backtracking 1 token\n", YYDEBUGSTR, yydepth);
#endif
                ctry++;
            }
            save->ctry = ctry;
            if (yyps->save == NULL)
            {
                /* If this is a first conflict in the stack, start saving lexemes */
                if (!yylexemes)
                {
                    yylexemes = (YYINT *) malloc((YYLVQUEUEGROWTH) * sizeof(YYINT));
                    if (yylexemes == NULL) goto yyenomem;
                    yylvals   = (YYSTYPE *) malloc((YYLVQUEUEGROWTH) * sizeof(YYSTYPE));
                    if (yylvals == NULL) goto yyenomem;
                    yylvlim   = yylvals + YYLVQUEUEGROWTH;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                    yylpsns   = (YYLTYPE *) malloc((YYLVQUEUEGROWTH) * sizeof(YYLTYPE));
                    if (yylpsns == NULL) goto yyenomem;
                    yylplim   = yylpsns + YYLVQUEUEGROWTH;
#endif
                }
                if (yylvp == yylve)
                {
                    yylvp  = yylve = yylvals;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                    yylpp  = yylpe = yylpsns;
#endif
                    yylexp = yylexemes;
                    if (yychar >= YYEOF)
                    {
                        *yylve++ = yylval;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                        *yylpe++ = yylloc;
#endif
                        *yylexp  = (YYINT) yychar;
                        yychar   = YYEMPTY;
                    }
                }
            }
            if (yychar >= YYEOF)
            {
                yylvp--;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                yylpp--;
#endif
                yylexp--;
                yychar = YYEMPTY;
            }
            save->lexeme = (int) (yylvp - yylvals);
            yyps->save   = save;
        }
        if (yytable[yyn] == ctry)
        {
#if YYDEBUG
            if (yydebug)
                fprintf(stderr, "%s[%d]: state %d, shifting to state %d\n",
                                YYDEBUGSTR, yydepth, yystate, yyctable[ctry]);
#endif
            if (yychar < 0)
            {
                yylvp++;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                yylpp++;
#endif
                yylexp++;
            }
            if (yystack.s_mark >= yystack.s_last && yygrowstack(&yystack) == YYENOMEM)
                goto yyoverflow;
            yystate = yyctable[ctry];
            *++yystack.s_mark = (YYINT) yystate;
            *++yystack.l_mark = yylval;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
            *++yystack.p_mark = yylloc;
#endif
            yychar  = YYEMPTY;
            if (yyerrflag > 0) --yyerrflag;
            goto yyloop;
        }
        else
        {
            yyn = yyctable[ctry];
            goto yyreduce;
        }
    } /* End of code dealing with conflicts */
#endif /* YYBTYACC */
    if (((yyn = yysindex[yystate]) != 0) && (yyn += yychar) >= 0 &&
            yyn <= YYTABLESIZE && yycheck[yyn] == (YYINT) yychar)
    {
#if YYDEBUG
        if (yydebug)
            fprintf(stderr, "%s[%d]: state %d, shifting to state %d\n",
                            YYDEBUGSTR, yydepth, yystate, yytable[yyn]);
#endif
        if (yystack.s_mark >= yystack.s_last && yygrowstack(&yystack) == YYENOMEM) goto yyoverflow;
        yystate = yytable[yyn];
        *++yystack.s_mark = yytable[yyn];
        *++yystack.l_mark = yylval;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
        *++yystack.p_mark = yylloc;
#endif
        yychar = YYEMPTY;
        if (yyerrflag > 0)  --yyerrflag;
        goto yyloop;
    }
    if (((yyn = yyrindex[yystate]) != 0) && (yyn += yychar) >= 0 &&
            yyn <= YYTABLESIZE && yycheck[yyn] == (YYINT) yychar)
    {
        yyn = yytable[yyn];
        goto yyreduce;
    }
    if (yyerrflag != 0) goto yyinrecovery;
#if YYBTYACC

    yynewerrflag = 1;
    goto yyerrhandler;
    goto yyerrlab; /* redundant goto avoids 'unused label' warning */

yyerrlab:
    /* explicit YYERROR from an action -- pop the rhs of the rule reduced
     * before looking for error recovery */
    yystack.s_mark -= yym;
    yystate = *yystack.s_mark;
    yystack.l_mark -= yym;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
    yystack.p_mark -= yym;
#endif

    yynewerrflag = 0;
yyerrhandler:
    while (yyps->save)
    {
        int ctry;
        YYParseState *save = yyps->save;
#if YYDEBUG
        if (yydebug)
            fprintf(stderr, "%s[%d]: ERROR in state %d, CONFLICT BACKTRACKING to state %d, %d tokens\n",
                            YYDEBUGSTR, yydepth, yystate, yyps->save->state,
                    (int)(yylvp - yylvals - yyps->save->lexeme));
#endif
        /* Memorize most forward-looking error state in case it's really an error. */
        if (yyerrctx == NULL || yyerrctx->lexeme < yylvp - yylvals)
        {
            /* Free old saved error context state */
            if (yyerrctx) yyFreeState(yyerrctx);
            /* Create and fill out new saved error context state */
            yyerrctx                 = yyNewState((unsigned)(yystack.s_mark - yystack.s_base + 1));
            if (yyerrctx == NULL) goto yyenomem;
            yyerrctx->save           = yyps->save;
            yyerrctx->state          = yystate;
            yyerrctx->errflag        = yyerrflag;
            yyerrctx->yystack.s_mark = yyerrctx->yystack.s_base + (yystack.s_mark - yystack.s_base);
            memcpy (yyerrctx->yystack.s_base, yystack.s_base, (size_t) (yystack.s_mark - yystack.s_base + 1) * sizeof(YYINT));
            yyerrctx->yystack.l_mark = yyerrctx->yystack.l_base + (yystack.l_mark - yystack.l_base);
            memcpy (yyerrctx->yystack.l_base, yystack.l_base, (size_t) (yystack.l_mark - yystack.l_base + 1) * sizeof(YYSTYPE));
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
            yyerrctx->yystack.p_mark = yyerrctx->yystack.p_base + (yystack.p_mark - yystack.p_base);
            memcpy (yyerrctx->yystack.p_base, yystack.p_base, (size_t) (yystack.p_mark - yystack.p_base + 1) * sizeof(YYLTYPE));
#endif
            yyerrctx->lexeme         = (int) (yylvp - yylvals);
        }
        yylvp          = yylvals   + save->lexeme;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
        yylpp          = yylpsns   + save->lexeme;
#endif
        yylexp         = yylexemes + save->lexeme;
        yychar         = YYEMPTY;
        yystack.s_mark = yystack.s_base + (save->yystack.s_mark - save->yystack.s_base);
        memcpy (yystack.s_base, save->yystack.s_base, (size_t) (yystack.s_mark - yystack.s_base + 1) * sizeof(YYINT));
        yystack.l_mark = yystack.l_base + (save->yystack.l_mark - save->yystack.l_base);
        memcpy (yystack.l_base, save->yystack.l_base, (size_t) (yystack.l_mark - yystack.l_base + 1) * sizeof(YYSTYPE));
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
        yystack.p_mark = yystack.p_base + (save->yystack.p_mark - save->yystack.p_base);
        memcpy (yystack.p_base, save->yystack.p_base, (size_t) (yystack.p_mark - yystack.p_base + 1) * sizeof(YYLTYPE));
#endif
        ctry           = ++save->ctry;
        yystate        = save->state;
        /* We tried shift, try reduce now */
        if ((yyn = yyctable[ctry]) >= 0) goto yyreduce;
        yyps->save     = save->save;
        save->save     = NULL;
        yyFreeState(save);

        /* Nothing left on the stack -- error */
        if (!yyps->save)
        {
#if YYDEBUG
            if (yydebug)
                fprintf(stderr, "%sdebug[%d,trial]: trial parse FAILED, entering ERROR mode\n",
                                YYPREFIX, yydepth);
#endif
            /* Restore state as it was in the most forward-advanced error */
            yylvp          = yylvals   + yyerrctx->lexeme;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
            yylpp          = yylpsns   + yyerrctx->lexeme;
#endif
            yylexp         = yylexemes + yyerrctx->lexeme;
            yychar         = yylexp[-1];
            yylval         = yylvp[-1];
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
            yylloc         = yylpp[-1];
#endif
            yystack.s_mark = yystack.s_base + (yyerrctx->yystack.s_mark - yyerrctx->yystack.s_base);
            memcpy (yystack.s_base, yyerrctx->yystack.s_base, (size_t) (yystack.s_mark - yystack.s_base + 1) * sizeof(YYINT));
            yystack.l_mark = yystack.l_base + (yyerrctx->yystack.l_mark - yyerrctx->yystack.l_base);
            memcpy (yystack.l_base, yyerrctx->yystack.l_base, (size_t) (yystack.l_mark - yystack.l_base + 1) * sizeof(YYSTYPE));
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
            yystack.p_mark = yystack.p_base + (yyerrctx->yystack.p_mark - yyerrctx->yystack.p_base);
            memcpy (yystack.p_base, yyerrctx->yystack.p_base, (size_t) (yystack.p_mark - yystack.p_base + 1) * sizeof(YYLTYPE));
#endif
            yystate        = yyerrctx->state;
            yyFreeState(yyerrctx);
            yyerrctx       = NULL;
        }
        yynewerrflag = 1;
    }
    if (yynewerrflag == 0) goto yyinrecovery;
#endif /* YYBTYACC */

    YYERROR_CALL("syntax error");
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
    yyerror_loc_range[1] = yylloc; /* lookahead position is error start position */
#endif

#if !YYBTYACC
    goto yyerrlab; /* redundant goto avoids 'unused label' warning */
yyerrlab:
#endif
    ++yynerrs;

yyinrecovery:
    if (yyerrflag < 3)
    {
        yyerrflag = 3;
        for (;;)
        {
            if (((yyn = yysindex[*yystack.s_mark]) != 0) && (yyn += YYERRCODE) >= 0 &&
                    yyn <= YYTABLESIZE && yycheck[yyn] == (YYINT) YYERRCODE)
            {
#if YYDEBUG
                if (yydebug)
                    fprintf(stderr, "%s[%d]: state %d, error recovery shifting to state %d\n",
                                    YYDEBUGSTR, yydepth, *yystack.s_mark, yytable[yyn]);
#endif
                if (yystack.s_mark >= yystack.s_last && yygrowstack(&yystack) == YYENOMEM) goto yyoverflow;
                yystate = yytable[yyn];
                *++yystack.s_mark = yytable[yyn];
                *++yystack.l_mark = yylval;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                /* lookahead position is error end position */
                yyerror_loc_range[2] = yylloc;
                YYLLOC_DEFAULT(yyloc, yyerror_loc_range, 2); /* position of error span */
                *++yystack.p_mark = yyloc;
#endif
                goto yyloop;
            }
            else
            {
#if YYDEBUG
                if (yydebug)
                    fprintf(stderr, "%s[%d]: error recovery discarding state %d\n",
                                    YYDEBUGSTR, yydepth, *yystack.s_mark);
#endif
                if (yystack.s_mark <= yystack.s_base) goto yyabort;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                /* the current TOS position is the error start position */
                yyerror_loc_range[1] = *yystack.p_mark;
#endif
#if defined(YYDESTRUCT_CALL)
#if YYBTYACC
                if (!yytrial)
#endif /* YYBTYACC */
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                    YYDESTRUCT_CALL("error: discarding state",
                                    yystos[*yystack.s_mark], yystack.l_mark, yystack.p_mark);
#else
                    YYDESTRUCT_CALL("error: discarding state",
                                    yystos[*yystack.s_mark], yystack.l_mark);
#endif /* defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED) */
#endif /* defined(YYDESTRUCT_CALL) */
                --yystack.s_mark;
                --yystack.l_mark;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                --yystack.p_mark;
#endif
            }
        }
    }
    else
    {
        if (yychar == YYEOF) goto yyabort;
#if YYDEBUG
        if (yydebug)
        {
            if ((yys = yyname[YYTRANSLATE(yychar)]) == NULL) yys = yyname[YYUNDFTOKEN];
            fprintf(stderr, "%s[%d]: state %d, error recovery discarding token %d (%s)\n",
                            YYDEBUGSTR, yydepth, yystate, yychar, yys);
        }
#endif
#if defined(YYDESTRUCT_CALL)
#if YYBTYACC
        if (!yytrial)
#endif /* YYBTYACC */
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
            YYDESTRUCT_CALL("error: discarding token", yychar, &yylval, &yylloc);
#else
            YYDESTRUCT_CALL("error: discarding token", yychar, &yylval);
#endif /* defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED) */
#endif /* defined(YYDESTRUCT_CALL) */
        yychar = YYEMPTY;
        goto yyloop;
    }

yyreduce:
    yym = yylen[yyn];
#if YYDEBUG
    if (yydebug)
    {
        fprintf(stderr, "%s[%d]: state %d, reducing by rule %d (%s)",
                        YYDEBUGSTR, yydepth, yystate, yyn, yyrule[yyn]);
#ifdef YYSTYPE_TOSTRING
#if YYBTYACC
        if (!yytrial)
#endif /* YYBTYACC */
            if (yym > 0)
            {
                int i;
                fputc('<', stderr);
                for (i = yym; i > 0; i--)
                {
                    if (i != yym) fputs(", ", stderr);
                    fputs(YYSTYPE_TOSTRING(yystos[yystack.s_mark[1-i]],
                                           yystack.l_mark[1-i]), stderr);
                }
                fputc('>', stderr);
            }
#endif
        fputc('\n', stderr);
    }
#endif
    if (yym > 0)
        yyval = yystack.l_mark[1-yym];
    else
        memset(&yyval, 0, sizeof yyval);
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)

    /* Perform position reduction */
    memset(&yyloc, 0, sizeof(yyloc));
#if YYBTYACC
    if (!yytrial)
#endif /* YYBTYACC */
    {
        YYLLOC_DEFAULT(yyloc, &yystack.p_mark[-yym], yym);
        /* just in case YYERROR is invoked within the action, save
           the start of the rhs as the error start position */
        yyerror_loc_range[1] = yystack.p_mark[1-yym];
    }
#endif

    switch (yyn)
    {
case 1:
#line 502 "src/gramatica.y"
	{
    }
#line 2050 "y.tab.c"
break;
case 2:
#line 505 "src/gramatica.y"
	{ yyerror("Error: Falta el delimitador ; al final del bloque ejecutable."); yyerrok; }
#line 2055 "y.tab.c"
break;
case 3:
#line 507 "src/gramatica.y"
	{ yyerror("Error: Falta el delimitador END al final del bloque ejecutable."); yyerrok; }
#line 2060 "y.tab.c"
break;
case 4:
#line 509 "src/gramatica.y"
	{ yyerror("Error: Falta el nombre del programa al inicio."); yyerrok; }
#line 2065 "y.tab.c"
break;
case 14:
#line 532 "src/gramatica.y"
	{
        for (int i = 0; i < cant_vars_declaradas; i++) {
            declarar_identificador(
                obtener_tabla_simbolos(),
                lista_vars_declaradas[i]->lexema,
                ID,
                yystack.l_mark[-1].tipo_dato,
                USO_VARIABLE_COMPTIME,
                yylineno
            );
        }
        cant_vars_declaradas = 0;
    }
#line 2082 "y.tab.c"
break;
case 15:
#line 546 "src/gramatica.y"
	{ yyerror("Error: Falta el tipo de dato en la declaración COMPTIME."); yyerrok; }
#line 2087 "y.tab.c"
break;
case 16:
#line 550 "src/gramatica.y"
	{ yyval.tipo_dato = TIPO_INTEGER; }
#line 2092 "y.tab.c"
break;
case 17:
#line 551 "src/gramatica.y"
	{ yyval.tipo_dato = TIPO_SINGLEF; }
#line 2097 "y.tab.c"
break;
case 18:
#line 556 "src/gramatica.y"
	{
        for (int i = 0; i < cant_vars_declaradas; i++) {
            declarar_identificador(
                obtener_tabla_simbolos(),
                lista_vars_declaradas[i]->lexema,
                ID,
                yystack.l_mark[-1].tipo_dato,
                USO_VARIABLE,
                yylineno
            );
            if (clase_actual_declaracion != NULL && tope_fn_decl == fn_depth_en_clase) {
                AtributoClase *at = calloc(1, sizeof(AtributoClase));
                at->nombre = strdup(lista_vars_declaradas[i]->lexema);
                at->tipo = yystack.l_mark[-1].tipo_dato;
                at->siguiente = NULL;
                if (clase_actual_declaracion->atributos == NULL) {
                    clase_actual_declaracion->atributos = at;
                } else {
                    AtributoClase *curr = clase_actual_declaracion->atributos;
                    while (curr->siguiente != NULL) curr = curr->siguiente;
                    curr->siguiente = at;
                }
                clase_actual_declaracion->cant_atributos++;
            }
        }
        cant_vars_declaradas = 0;
    }
#line 2128 "y.tab.c"
break;
case 19:
#line 587 "src/gramatica.y"
	{
        if (cant_vars_declaradas < 64) {
            lista_vars_declaradas[cant_vars_declaradas++] = yystack.l_mark[0].simbolo;
        }
    }
#line 2137 "y.tab.c"
break;
case 20:
#line 593 "src/gramatica.y"
	{
        cant_vars_declaradas = 0;
        if (cant_vars_declaradas < 64) {
            lista_vars_declaradas[cant_vars_declaradas++] = yystack.l_mark[0].simbolo;
        }
    }
#line 2147 "y.tab.c"
break;
case 21:
#line 603 "src/gramatica.y"
	{
        Simbolo *cls = yystack.l_mark[-1].simbolo ? buscar_identificador_semantico(obtener_tabla_simbolos(), yystack.l_mark[-1].simbolo->lexema) : NULL;
        if (!cls || cls->uso != USO_CLASE) {
            registrar_error(
                ETAPA_SEMANTICO,
                yylineno,
                "La clase '%s' no está declarada o no es una clase válida.",
                yystack.l_mark[-1].simbolo ? yystack.l_mark[-1].simbolo->lexema : "?"
            );
        }
        for (int i = 0; i < cant_vars_declaradas; i++) {
            Simbolo *obj = declarar_identificador(
                obtener_tabla_simbolos(),
                lista_vars_declaradas[i]->lexema,
                ID,
                TIPO_CLASE,
                USO_OBJETO,
                yylineno
            );
            if (obj && cls && cls->uso == USO_CLASE) {
                obj->tipo_clase = strdup(cls->lexema);
            } else if (obj && yystack.l_mark[-1].simbolo) {
                obj->tipo_clase = strdup(yystack.l_mark[-1].simbolo->lexema);
            }
        }
        cant_vars_declaradas = 0;
    }
#line 2178 "y.tab.c"
break;
case 22:
#line 634 "src/gramatica.y"
	{
        if (tope_fn_decl > 0) {
            tope_fn_decl--;
            if (!pila_fn_tiene_ret[tope_fn_decl] && pila_fn_decl[tope_fn_decl] != NULL) {
                Simbolo *fn_cerrada = pila_fn_decl[tope_fn_decl];
                registrar_error(
                    ETAPA_SEMANTICO,
                    yylineno,
                    "La función '%s' debe contener al menos una sentencia RET.",
                    fn_cerrada->nombre_original ? fn_cerrada->nombre_original : fn_cerrada->lexema
                );
            }
        }
        polaca_desapilar_actual();
        salir_ambito();
    }
#line 2198 "y.tab.c"
break;
case 23:
#line 651 "src/gramatica.y"
	{
        if (tope_fn_decl > 0) {
            tope_fn_decl--;
            if (!pila_fn_tiene_ret[tope_fn_decl] && pila_fn_decl[tope_fn_decl] != NULL) {
                Simbolo *fn_cerrada = pila_fn_decl[tope_fn_decl];
                registrar_error(
                    ETAPA_SEMANTICO,
                    yylineno,
                    "La función '%s' debe contener al menos una sentencia RET.",
                    fn_cerrada->nombre_original ? fn_cerrada->nombre_original : fn_cerrada->lexema
                );
            }
        }
        polaca_desapilar_actual();
        salir_ambito();
    }
#line 2218 "y.tab.c"
break;
case 24:
#line 668 "src/gramatica.y"
	{ yyerror("Error: Falta el nombre (identificador) de la función."); yyerrok; }
#line 2223 "y.tab.c"
break;
case 25:
#line 670 "src/gramatica.y"
	{ yyerror("Error: Faltan los parametros de la función."); yyerrok; }
#line 2228 "y.tab.c"
break;
case 26:
#line 675 "src/gramatica.y"
	{
        Simbolo *fn = declarar_identificador(
            obtener_tabla_simbolos(),
            yystack.l_mark[-1].simbolo->lexema,
            ID,
            yystack.l_mark[-3].tipo_dato,
            USO_FUNCION,
            yylineno
        );
        if (fn) {
            fn->tipo_retorno = yystack.l_mark[-3].tipo_dato;
        }
        if (tope_fn_decl < 32) {
            pila_fn_decl[tope_fn_decl] = fn;
            pila_fn_tiene_ret[tope_fn_decl] = false;
            tope_fn_decl++;
        }
        entrar_ambito(yystack.l_mark[-1].simbolo->lexema);
        Polaca *pf = crear_polaca(fn ? fn->lexema : yystack.l_mark[-1].simbolo->lexema);
        polaca_apilar_actual(pf);
    }
#line 2253 "y.tab.c"
break;
case 27:
#line 700 "src/gramatica.y"
	{
        Simbolo *fn = declarar_identificador(
            obtener_tabla_simbolos(),
            yystack.l_mark[-1].simbolo->lexema,
            ID,
            yystack.l_mark[-2].tipo_dato,
            USO_FUNCION,
            yylineno
        );
        if (fn) {
            fn->tipo_retorno = yystack.l_mark[-2].tipo_dato;
        }
        if (tope_fn_decl < 32) {
            pila_fn_decl[tope_fn_decl] = fn;
            pila_fn_tiene_ret[tope_fn_decl] = false;
            tope_fn_decl++;
        }
        entrar_ambito(yystack.l_mark[-1].simbolo->lexema);
        Polaca *pf = crear_polaca(fn ? fn->lexema : yystack.l_mark[-1].simbolo->lexema);
        polaca_apilar_actual(pf);
    }
#line 2278 "y.tab.c"
break;
case 29:
#line 726 "src/gramatica.y"
	{ yyerror("Error: Falta de ',' en declaración de parámetros."); yyerrok; }
#line 2283 "y.tab.c"
break;
case 31:
#line 732 "src/gramatica.y"
	{
        declarar_identificador(
            obtener_tabla_simbolos(),
            yystack.l_mark[0].simbolo->lexema,
            ID,
            yystack.l_mark[-1].tipo_dato,
            USO_PARAMETRO,
            yylineno
        );
        if (tope_fn_decl > 0 && pila_fn_decl[tope_fn_decl - 1] != NULL) {
            Simbolo *fn = pila_fn_decl[tope_fn_decl - 1];
            ParametroFormal *pf = calloc(1, sizeof(ParametroFormal));
            pf->nombre = strdup(yystack.l_mark[0].simbolo->lexema);
            pf->tipo = yystack.l_mark[-1].tipo_dato;
            pf->siguiente = NULL;
            if (fn->parametros == NULL) {
                fn->parametros = pf;
            } else {
                ParametroFormal *curr = fn->parametros;
                while (curr->siguiente != NULL) curr = curr->siguiente;
                curr->siguiente = pf;
            }
            fn->cant_parametros++;
        }
    }
#line 2312 "y.tab.c"
break;
case 32:
#line 758 "src/gramatica.y"
	{
        declarar_identificador(
            obtener_tabla_simbolos(),
            yystack.l_mark[0].simbolo->lexema,
            ID,
            yystack.l_mark[-1].tipo_dato,
            USO_PARAMETRO,
            yylineno
        );
        if (tope_fn_decl > 0 && pila_fn_decl[tope_fn_decl - 1] != NULL) {
            Simbolo *fn = pila_fn_decl[tope_fn_decl - 1];
            ParametroFormal *pf = calloc(1, sizeof(ParametroFormal));
            pf->nombre = strdup(yystack.l_mark[0].simbolo->lexema);
            pf->tipo = yystack.l_mark[-1].tipo_dato;
            pf->es_comptime = true;
            pf->siguiente = NULL;
            if (fn->parametros == NULL) {
                fn->parametros = pf;
            } else {
                ParametroFormal *curr = fn->parametros;
                while (curr->siguiente != NULL) curr = curr->siguiente;
                curr->siguiente = pf;
            }
            fn->cant_parametros++;
        }
    }
#line 2342 "y.tab.c"
break;
case 33:
#line 785 "src/gramatica.y"
	{ yyerror("Error: Falta el nombre del parámetro formal en la función."); yyerrok; }
#line 2347 "y.tab.c"
break;
case 34:
#line 789 "src/gramatica.y"
	{
        Simbolo *cls = declarar_identificador(
            obtener_tabla_simbolos(),
            yystack.l_mark[0].simbolo->lexema,
            CLASS,
            TIPO_CLASE,
            USO_CLASE,
            yylineno
        );
        clase_actual_declaracion = cls;
        fn_depth_en_clase = tope_fn_decl;
        entrar_ambito(yystack.l_mark[0].simbolo->lexema);
    }
#line 2364 "y.tab.c"
break;
case 35:
#line 802 "src/gramatica.y"
	{
        if (clase_actual_declaracion && clase_actual_declaracion->codigo_clase) {
            TablaSimbolos *ts = obtener_tabla_simbolos();
            for (int i = 0; i < TAM_TABLA; i++) {
                for (Simbolo *curr = ts->entradas[i]; curr != NULL; curr = curr->siguiente) {
                    if (curr->uso == USO_CLASE && curr != clase_actual_declaracion && curr->codigo_clase != NULL) {
                        if (strcmp(curr->codigo_clase, clase_actual_declaracion->codigo_clase) == 0) {
                            if (!clases_tienen_misma_estructura(ts, curr, clase_actual_declaracion)) {
                                registrar_error(
                                    ETAPA_SEMANTICO,
                                    yylineno,
                                    "La clase '%s' tiene el mismo código '%s' que la clase '%s', pero sus estructuras no son compatibles.",
                                    clase_actual_declaracion->nombre_original ? clase_actual_declaracion->nombre_original : clase_actual_declaracion->lexema,
                                    clase_actual_declaracion->codigo_clase,
                                    curr->nombre_original ? curr->nombre_original : curr->lexema
                                );
                            }
                        }
                    }
                }
            }
        }
        clase_actual_declaracion = NULL;
        salir_ambito();
    }
#line 2393 "y.tab.c"
break;
case 36:
#line 831 "src/gramatica.y"
	{
        if (clase_actual_declaracion != NULL) {
            clase_actual_declaracion->codigo_clase = strdup(yystack.l_mark[0].simbolo->lexema);
        }
    }
#line 2402 "y.tab.c"
break;
case 37:
#line 836 "src/gramatica.y"
	{ yyerror("Error: Ausencia del código en la declaración de la clase."); yyerrok; }
#line 2407 "y.tab.c"
break;
case 38:
#line 841 "src/gramatica.y"
	{
        if (cant_padres_declarados < 16) {
            lista_padres_declarados[cant_padres_declarados++] = strdup(yystack.l_mark[0].simbolo->lexema);
        }
    }
#line 2416 "y.tab.c"
break;
case 39:
#line 847 "src/gramatica.y"
	{
        cant_padres_declarados = 0;
        if (cant_padres_declarados < 16) {
            lista_padres_declarados[cant_padres_declarados++] = strdup(yystack.l_mark[0].simbolo->lexema);
        }
    }
#line 2426 "y.tab.c"
break;
case 40:
#line 857 "src/gramatica.y"
	{
        cant_padres_declarados = 0;
    }
#line 2433 "y.tab.c"
break;
case 41:
#line 861 "src/gramatica.y"
	{
        registrar_padres_clase(clase_actual_declaracion, yylineno);
    }
#line 2440 "y.tab.c"
break;
case 42:
#line 865 "src/gramatica.y"
	{ yyerror("Error: Ausencia de nombre o lista de clases después de extends."); yyerrok; }
#line 2445 "y.tab.c"
break;
case 48:
#line 881 "src/gramatica.y"
	{
        registrar_padres_clase(clase_actual_declaracion, yylineno);
    }
#line 2452 "y.tab.c"
break;
case 50:
#line 889 "src/gramatica.y"
	{ yyerror("Error: Falta de delimitador de sentencias ejecutables BEGIN."); yyerrok; }
#line 2457 "y.tab.c"
break;
case 53:
#line 896 "src/gramatica.y"
	{ yyerror("Error: Sentencia mal formada. Se omitió hasta el ';'."); yyerrok; }
#line 2462 "y.tab.c"
break;
case 54:
#line 898 "src/gramatica.y"
	{ yyerror("Error: Sentencia mal formada. Se omitió hasta el ';'."); yyerrok; }
#line 2467 "y.tab.c"
break;
case 60:
#line 911 "src/gramatica.y"
	{
        if (tope_fn_decl == 0) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "La sentencia RET solo puede utilizarse dentro de una función.");
        } else {
            pila_fn_tiene_ret[tope_fn_decl - 1] = true;
            Simbolo *fn = pila_fn_decl[tope_fn_decl - 1];
            TipoDato esperado = fn ? ((fn->tipo_retorno != TIPO_NO_ASIGNADO) ? fn->tipo_retorno : fn->tipo) : TIPO_NO_ASIGNADO;
            if (esperado != TIPO_NO_ASIGNADO && yystack.l_mark[-1].info_expr.tipo != TIPO_NO_ASIGNADO && esperado != yystack.l_mark[-1].info_expr.tipo) {
                registrar_error(
                    ETAPA_SEMANTICO,
                    yylineno,
                    "Incompatibilidad de tipos en RET: la función '%s' espera '%s' pero se retornó '%s'.",
                    fn->nombre_original ? fn->nombre_original : fn->lexema,
                    tipo_dato_a_string(esperado),
                    tipo_dato_a_string(yystack.l_mark[-1].info_expr.tipo)
                );
            }
        }
        polaca_emitir_operador("RET", yylineno);
    }
#line 2491 "y.tab.c"
break;
case 61:
#line 932 "src/gramatica.y"
	{
        if (tope_fn_decl == 0) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "La sentencia RET solo puede utilizarse dentro de una función.");
        } else {
            pila_fn_tiene_ret[tope_fn_decl - 1] = true;
            Simbolo *fn = pila_fn_decl[tope_fn_decl - 1];
            TipoDato esperado = fn ? ((fn->tipo_retorno != TIPO_NO_ASIGNADO) ? fn->tipo_retorno : fn->tipo) : TIPO_NO_ASIGNADO;
            if (esperado != TIPO_VOID && esperado != TIPO_NO_ASIGNADO) {
                registrar_error(
                    ETAPA_SEMANTICO,
                    yylineno,
                    "La función '%s' debe retornar un valor de tipo '%s'.",
                    fn->nombre_original ? fn->nombre_original : fn->lexema,
                    tipo_dato_a_string(esperado)
                );
            }
        }
        polaca_emitir_operador("RET", yylineno);
    }
#line 2514 "y.tab.c"
break;
case 62:
#line 955 "src/gramatica.y"
	{
        Simbolo *dest = yystack.l_mark[-2].simbolo;
        if (dest != NULL) {
            validar_asignacion_completa(dest, yystack.l_mark[0].info_expr, yylineno);
        }
        polaca_emitir_operador(":=", yylineno);
    }
#line 2525 "y.tab.c"
break;
case 63:
#line 963 "src/gramatica.y"
	{ yyerror("Error: Uso del símbolo '=' donde debe usarse ':='."); yyerrok; }
#line 2530 "y.tab.c"
break;
case 64:
#line 968 "src/gramatica.y"
	{
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), yystack.l_mark[0].simbolo->lexema);
        if (s == NULL) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "Variable o identificador '%s' no declarado o fuera de alcance.", yystack.l_mark[0].simbolo->lexema);
            s = yystack.l_mark[0].simbolo;
        } else if (s->uso == USO_FUNCION || s->uso == USO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se puede asignar a '%s' porque no es una variable u objeto.", yystack.l_mark[0].simbolo->lexema);
        }
        polaca_emitir_simbolo(s, yylineno);
        yyval.simbolo = s;
    }
#line 2545 "y.tab.c"
break;
case 65:
#line 980 "src/gramatica.y"
	{
        registrar_error(
            ETAPA_SEMANTICO,
            yylineno,
            "El acceso a atributos por nombre ('%s.%s') no está permitido (Tema 29); utilice acceso posicional '%s[indice]'.",
            yystack.l_mark[-2].simbolo->lexema,
            yystack.l_mark[0].simbolo->lexema,
            yystack.l_mark[-2].simbolo->lexema
        );
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), yystack.l_mark[-2].simbolo->lexema);
        if (s == NULL) {
            s = yystack.l_mark[-2].simbolo;
        }
        yyval.simbolo = s;
    }
#line 2564 "y.tab.c"
break;
case 66:
#line 996 "src/gramatica.y"
	{
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), yystack.l_mark[-3].simbolo->lexema);
        if (s == NULL) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "Variable o identificador '%s' no declarado o fuera de alcance.", yystack.l_mark[-3].simbolo->lexema);
            s = yystack.l_mark[-3].simbolo;
        } else if (s->uso != USO_OBJETO) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "El identificador '%s' no es un objeto válido para acceso posicional.", yystack.l_mark[-3].simbolo->lexema);
        }
        polaca_emitir_simbolo(s, yylineno);
        polaca_emitir_operador("[]", yylineno);

        Simbolo *res_sym = s;
        if (s && s->uso == USO_OBJETO && s->tipo_clase) {
            Simbolo *cls = buscar_clase_por_tipo(obtener_tabla_simbolos(), s->tipo_clase);
            if (cls) {
                if (yystack.l_mark[-1].info_expr.tipo != TIPO_INTEGER && yystack.l_mark[-1].info_expr.tipo != TIPO_NO_ASIGNADO) {
                    registrar_error(ETAPA_SEMANTICO, yylineno, "El índice de acceso posicional del objeto '%s' debe ser INTEGER.", yystack.l_mark[-3].simbolo->lexema);
                } else {
                    AtributoClase *attrs[64];
                    int n_attrs = recolectar_atributos_jerarquia(obtener_tabla_simbolos(), cls, attrs, 64);
                    if (n_attrs == 0) {
                        registrar_error(
                            ETAPA_SEMANTICO,
                            yylineno,
                            "La clase '%s' no posee atributos para acceso posicional.",
                            cls->nombre_original ? cls->nombre_original : s->tipo_clase
                        );
                    } else if (yystack.l_mark[-1].info_expr.es_comptime) {
                        long idx = yystack.l_mark[-1].info_expr.val_int;
                        if (idx < 0 || idx >= n_attrs) {
                            registrar_error(
                                ETAPA_SEMANTICO,
                                yylineno,
                                "Índice de atributo %ld fuera de rango [0..%d] en objeto '%s' (clase '%s').",
                                idx,
                                n_attrs - 1,
                                s->nombre_original ? s->nombre_original : s->lexema,
                                cls->nombre_original ? cls->nombre_original : s->tipo_clase
                            );
                        } else {
                            res_sym = calloc(1, sizeof(Simbolo));
                            *res_sym = *s;
                            res_sym->tipo = attrs[idx]->tipo;
                            res_sym->uso = USO_VARIABLE;
                        }
                    } else {
                        TipoDato tipo_comun = attrs[0]->tipo;
                        bool homogeneo = true;
                        for (int a = 1; a < n_attrs; a++) {
                            if (attrs[a]->tipo != tipo_comun) {
                                homogeneo = false;
                                break;
                            }
                        }
                        if (!homogeneo) {
                            registrar_error(
                                ETAPA_SEMANTICO,
                                yylineno,
                                "Acceso posicional dinámico en objeto '%s' requiere que los atributos de la clase '%s' tengan el mismo tipo (o use un índice constante/COMPTIME).",
                                s->nombre_original ? s->nombre_original : s->lexema,
                                cls->nombre_original ? cls->nombre_original : s->tipo_clase
                            );
                        } else {
                            res_sym = calloc(1, sizeof(Simbolo));
                            *res_sym = *s;
                            res_sym->tipo = tipo_comun;
                            res_sym->uso = USO_VARIABLE;
                        }
                    }
                }
            }
        }
        yyval.simbolo = res_sym;
    }
#line 2642 "y.tab.c"
break;
case 67:
#line 1074 "src/gramatica.y"
	{
        if (yystack.l_mark[-1].info_expr.tipo == TIPO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se puede imprimir directamente un objeto con POUT.");
        }
        polaca_emitir_operador("POUT", yylineno);
    }
#line 2652 "y.tab.c"
break;
case 68:
#line 1081 "src/gramatica.y"
	{
        polaca_emitir_simbolo(yystack.l_mark[-1].simbolo, yylineno);
        polaca_emitir_operador("POUT", yylineno);
    }
#line 2660 "y.tab.c"
break;
case 69:
#line 1086 "src/gramatica.y"
	{ yyerror("Error: Falta argumento en sentencia pout."); yyerrok; }
#line 2665 "y.tab.c"
break;
case 70:
#line 1088 "src/gramatica.y"
	{ yyerror("Error: Falta argumento en sentencia pout."); yyerrok; }
#line 2670 "y.tab.c"
break;
case 71:
#line 1093 "src/gramatica.y"
	{
        polaca_emitir_operador("+", yylineno);
        yyval.info_expr.simbolo_ref = NULL;
        yyval.info_expr.tipo = (yystack.l_mark[-2].info_expr.tipo == TIPO_SINGLEF || yystack.l_mark[0].info_expr.tipo == TIPO_SINGLEF) ? TIPO_SINGLEF : TIPO_INTEGER;
        if (yystack.l_mark[-2].info_expr.tipo == TIPO_CLASE || yystack.l_mark[0].info_expr.tipo == TIPO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se permiten operaciones aritméticas sobre objetos.");
        } else if (yystack.l_mark[-2].info_expr.tipo != TIPO_NO_ASIGNADO && yystack.l_mark[0].info_expr.tipo != TIPO_NO_ASIGNADO && yystack.l_mark[-2].info_expr.tipo != yystack.l_mark[0].info_expr.tipo) {
            registrar_error(
                ETAPA_SEMANTICO,
                yylineno,
                "Tipos incompatibles en operación aritmética: no se puede operar entre '%s' y '%s' sin conversión explícita TOSF.",
                tipo_dato_a_string(yystack.l_mark[-2].info_expr.tipo),
                tipo_dato_a_string(yystack.l_mark[0].info_expr.tipo)
            );
        }
        if (yystack.l_mark[-2].info_expr.es_comptime && yystack.l_mark[0].info_expr.es_comptime) {
            yyval.info_expr.es_comptime = true;
            if (yyval.info_expr.tipo == TIPO_INTEGER) {
                yyval.info_expr.val_int = yystack.l_mark[-2].info_expr.val_int + yystack.l_mark[0].info_expr.val_int;
                yyval.info_expr.val_float = (double)yyval.info_expr.val_int;
            } else {
                yyval.info_expr.val_float = yystack.l_mark[-2].info_expr.val_float + yystack.l_mark[0].info_expr.val_float;
                yyval.info_expr.val_int = (long)yyval.info_expr.val_float;
            }
        } else {
            yyval.info_expr.es_comptime = false;
        }
    }
#line 2702 "y.tab.c"
break;
case 72:
#line 1122 "src/gramatica.y"
	{
        polaca_emitir_operador("-", yylineno);
        yyval.info_expr.simbolo_ref = NULL;
        yyval.info_expr.tipo = (yystack.l_mark[-2].info_expr.tipo == TIPO_SINGLEF || yystack.l_mark[0].info_expr.tipo == TIPO_SINGLEF) ? TIPO_SINGLEF : TIPO_INTEGER;
        if (yystack.l_mark[-2].info_expr.tipo == TIPO_CLASE || yystack.l_mark[0].info_expr.tipo == TIPO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se permiten operaciones aritméticas sobre objetos.");
        } else if (yystack.l_mark[-2].info_expr.tipo != TIPO_NO_ASIGNADO && yystack.l_mark[0].info_expr.tipo != TIPO_NO_ASIGNADO && yystack.l_mark[-2].info_expr.tipo != yystack.l_mark[0].info_expr.tipo) {
            registrar_error(
                ETAPA_SEMANTICO,
                yylineno,
                "Tipos incompatibles en operación aritmética: no se puede operar entre '%s' y '%s' sin conversión explícita TOSF.",
                tipo_dato_a_string(yystack.l_mark[-2].info_expr.tipo),
                tipo_dato_a_string(yystack.l_mark[0].info_expr.tipo)
            );
        }
        if (yystack.l_mark[-2].info_expr.es_comptime && yystack.l_mark[0].info_expr.es_comptime) {
            yyval.info_expr.es_comptime = true;
            if (yyval.info_expr.tipo == TIPO_INTEGER) {
                yyval.info_expr.val_int = yystack.l_mark[-2].info_expr.val_int - yystack.l_mark[0].info_expr.val_int;
                yyval.info_expr.val_float = (double)yyval.info_expr.val_int;
            } else {
                yyval.info_expr.val_float = yystack.l_mark[-2].info_expr.val_float - yystack.l_mark[0].info_expr.val_float;
                yyval.info_expr.val_int = (long)yyval.info_expr.val_float;
            }
        } else {
            yyval.info_expr.es_comptime = false;
        }
    }
#line 2734 "y.tab.c"
break;
case 73:
#line 1151 "src/gramatica.y"
	{ yyerror("Error: Falta operando en la expresión después de '+'."); yyerrok; yyval.info_expr.es_comptime = false; }
#line 2739 "y.tab.c"
break;
case 74:
#line 1153 "src/gramatica.y"
	{ yyerror("Error: Falta operando en la expresión después de '-'."); yyerrok; yyval.info_expr.es_comptime = false; }
#line 2744 "y.tab.c"
break;
case 75:
#line 1155 "src/gramatica.y"
	{
        yyval.info_expr = yystack.l_mark[0].info_expr;
    }
#line 2751 "y.tab.c"
break;
case 76:
#line 1162 "src/gramatica.y"
	{
        polaca_emitir_operador("*", yylineno);
        yyval.info_expr.simbolo_ref = NULL;
        yyval.info_expr.tipo = (yystack.l_mark[-2].info_expr.tipo == TIPO_SINGLEF || yystack.l_mark[0].info_expr.tipo == TIPO_SINGLEF) ? TIPO_SINGLEF : TIPO_INTEGER;
        if (yystack.l_mark[-2].info_expr.tipo == TIPO_CLASE || yystack.l_mark[0].info_expr.tipo == TIPO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se permiten operaciones aritméticas sobre objetos.");
        } else if (yystack.l_mark[-2].info_expr.tipo != TIPO_NO_ASIGNADO && yystack.l_mark[0].info_expr.tipo != TIPO_NO_ASIGNADO && yystack.l_mark[-2].info_expr.tipo != yystack.l_mark[0].info_expr.tipo) {
            registrar_error(
                ETAPA_SEMANTICO,
                yylineno,
                "Tipos incompatibles en operación aritmética: no se puede operar entre '%s' y '%s' sin conversión explícita TOSF.",
                tipo_dato_a_string(yystack.l_mark[-2].info_expr.tipo),
                tipo_dato_a_string(yystack.l_mark[0].info_expr.tipo)
            );
        }
        if (yystack.l_mark[-2].info_expr.es_comptime && yystack.l_mark[0].info_expr.es_comptime) {
            yyval.info_expr.es_comptime = true;
            if (yyval.info_expr.tipo == TIPO_INTEGER) {
                yyval.info_expr.val_int = yystack.l_mark[-2].info_expr.val_int * yystack.l_mark[0].info_expr.val_int;
                yyval.info_expr.val_float = (double)yyval.info_expr.val_int;
            } else {
                yyval.info_expr.val_float = yystack.l_mark[-2].info_expr.val_float * yystack.l_mark[0].info_expr.val_float;
                yyval.info_expr.val_int = (long)yyval.info_expr.val_float;
            }
        } else {
            yyval.info_expr.es_comptime = false;
        }
    }
#line 2783 "y.tab.c"
break;
case 77:
#line 1191 "src/gramatica.y"
	{
        polaca_emitir_operador("/", yylineno);
        yyval.info_expr.simbolo_ref = NULL;
        yyval.info_expr.tipo = (yystack.l_mark[-2].info_expr.tipo == TIPO_SINGLEF || yystack.l_mark[0].info_expr.tipo == TIPO_SINGLEF) ? TIPO_SINGLEF : TIPO_INTEGER;
        if (yystack.l_mark[-2].info_expr.tipo == TIPO_CLASE || yystack.l_mark[0].info_expr.tipo == TIPO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se permiten operaciones aritméticas sobre objetos.");
        } else if (yystack.l_mark[-2].info_expr.tipo != TIPO_NO_ASIGNADO && yystack.l_mark[0].info_expr.tipo != TIPO_NO_ASIGNADO && yystack.l_mark[-2].info_expr.tipo != yystack.l_mark[0].info_expr.tipo) {
            registrar_error(
                ETAPA_SEMANTICO,
                yylineno,
                "Tipos incompatibles en operación aritmética: no se puede operar entre '%s' y '%s' sin conversión explícita TOSF.",
                tipo_dato_a_string(yystack.l_mark[-2].info_expr.tipo),
                tipo_dato_a_string(yystack.l_mark[0].info_expr.tipo)
            );
        }
        if (yystack.l_mark[-2].info_expr.es_comptime && yystack.l_mark[0].info_expr.es_comptime) {
            if ((yyval.info_expr.tipo == TIPO_INTEGER && yystack.l_mark[0].info_expr.val_int == 0) || (yyval.info_expr.tipo == TIPO_SINGLEF && yystack.l_mark[0].info_expr.val_float == 0.0)) {
                registrar_error(ETAPA_SEMANTICO, yylineno, "División por cero en evaluación de expresión COMPTIME.");
                yyval.info_expr.es_comptime = false;
            } else {
                yyval.info_expr.es_comptime = true;
                if (yyval.info_expr.tipo == TIPO_INTEGER) {
                    yyval.info_expr.val_int = yystack.l_mark[-2].info_expr.val_int / yystack.l_mark[0].info_expr.val_int;
                    yyval.info_expr.val_float = (double)yyval.info_expr.val_int;
                } else {
                    yyval.info_expr.val_float = yystack.l_mark[-2].info_expr.val_float / yystack.l_mark[0].info_expr.val_float;
                    yyval.info_expr.val_int = (long)yyval.info_expr.val_float;
                }
            }
        } else {
            yyval.info_expr.es_comptime = false;
        }
    }
#line 2820 "y.tab.c"
break;
case 78:
#line 1225 "src/gramatica.y"
	{ yyerror("Error: Falta operando en la expresión después de '*'."); yyerrok; yyval.info_expr.es_comptime = false; }
#line 2825 "y.tab.c"
break;
case 79:
#line 1227 "src/gramatica.y"
	{ yyerror("Error: Falta operando en la expresión después de '/'."); yyerrok; yyval.info_expr.es_comptime = false; }
#line 2830 "y.tab.c"
break;
case 80:
#line 1229 "src/gramatica.y"
	{
        yyval.info_expr = yystack.l_mark[0].info_expr;
    }
#line 2837 "y.tab.c"
break;
case 81:
#line 1236 "src/gramatica.y"
	{
        yyval.info_expr = yystack.l_mark[0].info_expr;
    }
#line 2844 "y.tab.c"
break;
case 82:
#line 1239 "src/gramatica.y"
	{
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), yystack.l_mark[-2].simbolo->lexema);
        if (s == NULL) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "Variable o identificador '%s' no declarado o fuera de alcance.", yystack.l_mark[-2].simbolo->lexema);
            s = yystack.l_mark[-2].simbolo;
        } else if (s->uso == USO_FUNCION || s->uso == USO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se puede asignar a '%s' porque no es una variable u objeto.", yystack.l_mark[-2].simbolo->lexema);
        }
        polaca_emitir_simbolo(s, yylineno);
    }
#line 2858 "y.tab.c"
break;
case 83:
#line 1249 "src/gramatica.y"
	{
        polaca_emitir_operador(":=", yylineno);
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), yystack.l_mark[-5].simbolo->lexema);
        validar_asignacion_completa(s, yystack.l_mark[-1].info_expr, yylineno);
        emitir_valor_comptime_o_simbolo(s ? s : yystack.l_mark[-5].simbolo, yylineno);
        yyval.info_expr.es_comptime = false;
        yyval.info_expr.simbolo_ref = s;
        yyval.info_expr.tipo = s ? s->tipo : yystack.l_mark[-1].info_expr.tipo;
    }
#line 2871 "y.tab.c"
break;
case 84:
#line 1262 "src/gramatica.y"
	{
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), yystack.l_mark[0].simbolo->lexema);
        if (s == NULL) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "Variable o identificador '%s' no declarado o fuera de alcance.", yystack.l_mark[0].simbolo->lexema);
            s = yystack.l_mark[0].simbolo;
        } else if (s->uso == USO_FUNCION || s->uso == USO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se puede utilizar '%s' como operando porque no es una variable u objeto.", yystack.l_mark[0].simbolo->lexema);
        }
        yyval.info_expr.simbolo_ref = s;
        yyval.info_expr.tipo = s ? s->tipo : TIPO_NO_ASIGNADO;
        if (s != NULL && s->uso == USO_VARIABLE_COMPTIME) {
            if (!s->valor_comptime_valido) {
                registrar_error(ETAPA_SEMANTICO, yylineno, "La variable COMPTIME '%s' se utiliza antes de haber sido inicializada.", yystack.l_mark[0].simbolo->lexema);
                yyval.info_expr.es_comptime = false;
                polaca_emitir_simbolo(s, yylineno);
            } else {
                yyval.info_expr.es_comptime = true;
                yyval.info_expr.val_int = s->valor_int;
                yyval.info_expr.val_float = s->valor_float;
                emitir_valor_comptime_o_simbolo(s, yylineno);
            }
        } else {
            yyval.info_expr.es_comptime = false;
            polaca_emitir_simbolo(s, yylineno);
        }
    }
#line 2901 "y.tab.c"
break;
case 85:
#line 1289 "src/gramatica.y"
	{
        registrar_error(
            ETAPA_SEMANTICO,
            yylineno,
            "El acceso a atributos por nombre ('%s.%s') no está permitido (Tema 29); utilice acceso posicional '%s[indice]'.",
            yystack.l_mark[-2].simbolo->lexema,
            yystack.l_mark[0].simbolo->lexema,
            yystack.l_mark[-2].simbolo->lexema
        );
        yyval.info_expr.es_comptime = false;
        yyval.info_expr.simbolo_ref = NULL;
        yyval.info_expr.tipo = TIPO_NO_ASIGNADO;
    }
#line 2918 "y.tab.c"
break;
case 86:
#line 1303 "src/gramatica.y"
	{
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), yystack.l_mark[-3].simbolo->lexema);
        if (s == NULL) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "Variable o identificador '%s' no declarado o fuera de alcance.", yystack.l_mark[-3].simbolo->lexema);
            s = yystack.l_mark[-3].simbolo;
        } else if (s->uso != USO_OBJETO) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "El identificador '%s' no es un objeto válido para acceso posicional.", yystack.l_mark[-3].simbolo->lexema);
        }
        polaca_emitir_simbolo(s ? s : yystack.l_mark[-3].simbolo, yylineno);
        polaca_emitir_operador("[]", yylineno);
        yyval.info_expr.es_comptime = false;
        yyval.info_expr.simbolo_ref = s;
        yyval.info_expr.tipo = TIPO_NO_ASIGNADO;

        if (s && s->uso == USO_OBJETO && s->tipo_clase) {
            Simbolo *cls = buscar_clase_por_tipo(obtener_tabla_simbolos(), s->tipo_clase);
            if (cls) {
                if (yystack.l_mark[-1].info_expr.tipo != TIPO_INTEGER && yystack.l_mark[-1].info_expr.tipo != TIPO_NO_ASIGNADO) {
                    registrar_error(ETAPA_SEMANTICO, yylineno, "El índice de acceso posicional del objeto '%s' debe ser INTEGER.", yystack.l_mark[-3].simbolo->lexema);
                } else {
                    AtributoClase *attrs[64];
                    int n_attrs = recolectar_atributos_jerarquia(obtener_tabla_simbolos(), cls, attrs, 64);
                    if (n_attrs == 0) {
                        registrar_error(
                            ETAPA_SEMANTICO,
                            yylineno,
                            "La clase '%s' no posee atributos para acceso posicional.",
                            cls->nombre_original ? cls->nombre_original : s->tipo_clase
                        );
                    } else if (yystack.l_mark[-1].info_expr.es_comptime) {
                        long idx = yystack.l_mark[-1].info_expr.val_int;
                        if (idx < 0 || idx >= n_attrs) {
                            registrar_error(
                                ETAPA_SEMANTICO,
                                yylineno,
                                "Índice de atributo %ld fuera de rango [0..%d] en objeto '%s' (clase '%s').",
                                idx,
                                n_attrs - 1,
                                s->nombre_original ? s->nombre_original : s->lexema,
                                cls->nombre_original ? cls->nombre_original : s->tipo_clase
                            );
                        } else {
                            yyval.info_expr.tipo = attrs[idx]->tipo;
                        }
                    } else {
                        TipoDato tipo_comun = attrs[0]->tipo;
                        bool homogeneo = true;
                        for (int a = 1; a < n_attrs; a++) {
                            if (attrs[a]->tipo != tipo_comun) {
                                homogeneo = false;
                                break;
                            }
                        }
                        if (!homogeneo) {
                            registrar_error(
                                ETAPA_SEMANTICO,
                                yylineno,
                                "Acceso posicional dinámico en objeto '%s' requiere que los atributos de la clase '%s' tengan el mismo tipo (o use un índice constante/COMPTIME).",
                                s->nombre_original ? s->nombre_original : s->lexema,
                                cls->nombre_original ? cls->nombre_original : s->tipo_clase
                            );
                        } else {
                            yyval.info_expr.tipo = tipo_comun;
                        }
                    }
                }
            }
        }
    }
#line 2991 "y.tab.c"
break;
case 87:
#line 1373 "src/gramatica.y"
	{
        yyval.info_expr.es_comptime = false;
        yyval.info_expr.simbolo_ref = NULL;
        yyval.info_expr.tipo = yystack.l_mark[0].tipo_dato;
    }
#line 3000 "y.tab.c"
break;
case 88:
#line 1379 "src/gramatica.y"
	{
        yyval.info_expr.es_comptime = false;
        yyval.info_expr.simbolo_ref = NULL;
        yyval.info_expr.tipo = yystack.l_mark[0].tipo_dato;
    }
#line 3009 "y.tab.c"
break;
case 89:
#line 1385 "src/gramatica.y"
	{
        polaca_emitir_operador("TOSF", yylineno);
        yyval.info_expr.es_comptime = yystack.l_mark[-1].info_expr.es_comptime;
        yyval.info_expr.tipo = TIPO_SINGLEF;
        yyval.info_expr.val_float = yystack.l_mark[-1].info_expr.es_comptime ? (double)yystack.l_mark[-1].info_expr.val_int : 0.0;
        yyval.info_expr.val_int = (long)yyval.info_expr.val_float;
        yyval.info_expr.simbolo_ref = NULL;
    }
#line 3021 "y.tab.c"
break;
case 90:
#line 1394 "src/gramatica.y"
	{
        if (yystack.l_mark[0].simbolo != NULL) {
            polaca_emitir_simbolo(yystack.l_mark[0].simbolo, yylineno);
            yyval.info_expr.es_comptime = true;
            yyval.info_expr.simbolo_ref = yystack.l_mark[0].simbolo;
            yyval.info_expr.tipo = yystack.l_mark[0].simbolo->tipo;
            if (yystack.l_mark[0].simbolo->tipo == TIPO_INTEGER) {
                yyval.info_expr.val_int = parsear_valor_entero(yystack.l_mark[0].simbolo->lexema);
                yyval.info_expr.val_float = (double)yyval.info_expr.val_int;
            } else {
                yyval.info_expr.val_float = parsear_valor_float(yystack.l_mark[0].simbolo->lexema);
                yyval.info_expr.val_int = (long)yyval.info_expr.val_float;
            }
        } else {
            yyval.info_expr.es_comptime = false;
            yyval.info_expr.simbolo_ref = NULL;
            yyval.info_expr.tipo = TIPO_NO_ASIGNADO;
        }
    }
#line 3044 "y.tab.c"
break;
case 91:
#line 1417 "src/gramatica.y"
	{
        yyval.tipo_dato = finalizar_invocacion_con_orden();
    }
#line 3051 "y.tab.c"
break;
case 92:
#line 1421 "src/gramatica.y"
	{ yyerror("Error: Falta el orden de evaluación de parámetros entre '[' y ']'."); yyerrok; yyval.tipo_dato = TIPO_NO_ASIGNADO; }
#line 3056 "y.tab.c"
break;
case 93:
#line 1426 "src/gramatica.y"
	{
        iniciar_invocacion(yystack.l_mark[-1].simbolo->lexema, yylineno);
    }
#line 3063 "y.tab.c"
break;
case 94:
#line 1433 "src/gramatica.y"
	{
        yyval.tipo_dato = finalizar_invocacion_con_orden();
    }
#line 3070 "y.tab.c"
break;
case 95:
#line 1437 "src/gramatica.y"
	{ yyerror("Error: Falta el orden de evaluación de parámetros entre '[' y ']'."); yyerrok; yyval.tipo_dato = TIPO_NO_ASIGNADO; }
#line 3075 "y.tab.c"
break;
case 96:
#line 1442 "src/gramatica.y"
	{
        Simbolo *metodo_sym = NULL;
        Simbolo *cls_metodo = NULL;
        bool error_reportado = false;
        Simbolo *obj = buscar_identificador_semantico(obtener_tabla_simbolos(), yystack.l_mark[-3].simbolo->lexema);
        if (!obj || obj->uso != USO_OBJETO) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "El identificador '%s' no es un objeto válido.", yystack.l_mark[-3].simbolo->lexema);
            error_reportado = true;
        } else if (obj->tipo_clase) {
            Simbolo *cls = buscar_clase_por_tipo(obtener_tabla_simbolos(), obj->tipo_clase);
            if (cls) {
                ResultadoBusquedaMiembro res_m;
                if (resolver_miembro_herencia(obtener_tabla_simbolos(), cls, yystack.l_mark[-1].simbolo->lexema, yylineno, &res_m)) {
                    if (res_m.uso == USO_FUNCION) {
                        metodo_sym = res_m.simbolo_metodo;
                        cls_metodo = res_m.simbolo_clase_origen;
                    } else {
                        registrar_error(ETAPA_SEMANTICO, yylineno, "El miembro '%s' de la clase '%s' no es un método invocable.", yystack.l_mark[-1].simbolo->lexema, cls->nombre_original ? cls->nombre_original : obj->tipo_clase);
                        error_reportado = true;
                    }
                } else {
                    error_reportado = true;
                }
            }
        }
        iniciar_invocacion_simbolo(metodo_sym, (obj && obj->uso == USO_OBJETO) ? obj : NULL, cls_metodo, error_reportado, yystack.l_mark[-1].simbolo->lexema, yylineno);
    }
#line 3106 "y.tab.c"
break;
case 98:
#line 1474 "src/gramatica.y"
	{ yyerror("Error: Falta el orden de evaluación de parámetros entre '[' y ']'."); yyerrok; }
#line 3111 "y.tab.c"
break;
case 99:
#line 1479 "src/gramatica.y"
	{
        long val = parsear_valor_entero(yystack.l_mark[0].simbolo ? yystack.l_mark[0].simbolo->lexema : "0");
        agregar_orden_invocacion((int)val);
    }
#line 3119 "y.tab.c"
break;
case 101:
#line 1485 "src/gramatica.y"
	{
        long val = parsear_valor_entero(yystack.l_mark[0].simbolo ? yystack.l_mark[0].simbolo->lexema : "0");
        agregar_orden_invocacion((int)val);
    }
#line 3127 "y.tab.c"
break;
case 106:
#line 1503 "src/gramatica.y"
	{
        if (tope_invocaciones > 0) {
            Invocacion *inv = &pila_invocaciones[tope_invocaciones - 1];
            Polaca *p = obtener_polaca_actual();
            polaca_desapilar_actual();
            if (inv->cant_args < 16) {
                inv->args_polaca[inv->cant_args] = p;
                inv->args_comptime[inv->cant_args] = yystack.l_mark[0].info_expr.es_comptime;
                inv->cant_args++;
            }
        }
    }
#line 3143 "y.tab.c"
break;
case 107:
#line 1519 "src/gramatica.y"
	{
        Polaca *p = crear_polaca("param_tmp");
        polaca_apilar_actual(p);
    }
#line 3151 "y.tab.c"
break;
case 108:
#line 1527 "src/gramatica.y"
	{
        yyval.info_expr = yystack.l_mark[0].info_expr;
    }
#line 3158 "y.tab.c"
break;
case 109:
#line 1530 "src/gramatica.y"
	{
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), yystack.l_mark[-1].simbolo->lexema);
        if (s == NULL) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "Variable o identificador '%s' no declarado o fuera de alcance.", yystack.l_mark[-1].simbolo->lexema);
            s = yystack.l_mark[-1].simbolo;
        } else if (s->uso == USO_FUNCION || s->uso == USO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se puede asignar a '%s' porque no es una variable u objeto.", yystack.l_mark[-1].simbolo->lexema);
        }
        polaca_emitir_simbolo(s, yylineno);
    }
#line 3172 "y.tab.c"
break;
case 110:
#line 1540 "src/gramatica.y"
	{
        polaca_emitir_operador(":=", yylineno);
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), yystack.l_mark[-3].simbolo->lexema);
        validar_asignacion_completa(s, yystack.l_mark[0].info_expr, yylineno);
        emitir_valor_comptime_o_simbolo(s ? s : yystack.l_mark[-3].simbolo, yylineno);
        yyval.info_expr.es_comptime = false;
        yyval.info_expr.tipo = yystack.l_mark[0].info_expr.tipo;
        yyval.info_expr.simbolo_ref = s;
    }
#line 3185 "y.tab.c"
break;
case 111:
#line 1553 "src/gramatica.y"
	{ cant_errores++; }
#line 3190 "y.tab.c"
break;
case 112:
#line 1555 "src/gramatica.y"
	{ cant_errores++; }
#line 3195 "y.tab.c"
break;
case 113:
#line 1560 "src/gramatica.y"
	{
        if (yystack.l_mark[0].simbolo != NULL && parsear_valor_entero(yystack.l_mark[0].simbolo->lexema) > 32767) {
            registrar_error(ETAPA_LEXICO, yylineno, "Constante entera positiva '%s' fuera del rango de 16 bits con signo [-32768..32767].", yystack.l_mark[0].simbolo->lexema);
        }
        yyval.simbolo = yystack.l_mark[0].simbolo;
    }
#line 3205 "y.tab.c"
break;
case 114:
#line 1567 "src/gramatica.y"
	{
        yyval.simbolo = yystack.l_mark[0].simbolo;
    }
#line 3212 "y.tab.c"
break;
case 115:
#line 1571 "src/gramatica.y"
	{
        if (yystack.l_mark[0].simbolo != NULL && parsear_valor_entero(yystack.l_mark[0].simbolo->lexema) > 32767) {
            registrar_error(ETAPA_LEXICO, yylineno, "Constante entera positiva '+%s' fuera del rango de 16 bits con signo [-32768..32767].", yystack.l_mark[0].simbolo->lexema);
        }
        yyval.simbolo = yystack.l_mark[0].simbolo;
    }
#line 3222 "y.tab.c"
break;
case 116:
#line 1578 "src/gramatica.y"
	{
        yyval.simbolo = yystack.l_mark[0].simbolo;
    }
#line 3229 "y.tab.c"
break;
case 117:
#line 1582 "src/gramatica.y"
	{
        yyval.simbolo = (yystack.l_mark[0].simbolo != NULL) ? cambiar_signo_constante(yystack.l_mark[0].simbolo, -1) : NULL;
    }
#line 3236 "y.tab.c"
break;
case 118:
#line 1586 "src/gramatica.y"
	{
        yyval.simbolo = (yystack.l_mark[0].simbolo != NULL) ? cambiar_signo_constante(yystack.l_mark[0].simbolo, -1) : NULL;
    }
#line 3243 "y.tab.c"
break;
case 119:
#line 1590 "src/gramatica.y"
	{
        yyval.simbolo = NULL;
    }
#line 3250 "y.tab.c"
break;
case 120:
#line 1594 "src/gramatica.y"
	{
        yyval.simbolo = NULL;
    }
#line 3257 "y.tab.c"
break;
case 121:
#line 1598 "src/gramatica.y"
	{
        yyval.simbolo = NULL;
    }
#line 3264 "y.tab.c"
break;
case 123:
#line 1606 "src/gramatica.y"
	{ yyerror("Error: Estructura IF mal cerrada (posiblemente falta END_IF o el delimitador ';')."); yyerrok; }
#line 3269 "y.tab.c"
break;
case 124:
#line 1608 "src/gramatica.y"
	{ yyerror("Error: Falta '(' en la condición de selección."); yyerrok; }
#line 3274 "y.tab.c"
break;
case 125:
#line 1610 "src/gramatica.y"
	{ yyerror("Error: Falta ')' en la condición de selección."); yyerrok; }
#line 3279 "y.tab.c"
break;
case 126:
#line 1615 "src/gramatica.y"
	{
        if (tope_if_comptime < 32) {
            pila_if_comptime[tope_if_comptime].es_comptime = ultima_condicion_comptime;
            pila_if_comptime[tope_if_comptime].valor_cond = ultima_condicion_valor;
            pila_if_comptime[tope_if_comptime].en_else = false;
            tope_if_comptime++;
        }
        if (!ultima_condicion_comptime) {
            anidamiento_control_no_comptime++;
        }
        int celda_bf = polaca_emitir_celda_vacia(yylineno);
        polaca_emitir_operador("BF", yylineno);
        polaca_apilar_salto(celda_bf);
    }
#line 3297 "y.tab.c"
break;
case 127:
#line 1633 "src/gramatica.y"
	{
        if (tope_if_comptime > 0) {
            bool c_comp = pila_if_comptime[--tope_if_comptime].es_comptime;
            if (!c_comp) {
                anidamiento_control_no_comptime--;
            }
        }
        int celda_bi = polaca_desapilar_salto();
        polaca_poner_destino(celda_bi, polaca_posicion_actual());
    }
#line 3311 "y.tab.c"
break;
case 128:
#line 1644 "src/gramatica.y"
	{
        if (tope_if_comptime > 0) {
            bool c_comp = pila_if_comptime[--tope_if_comptime].es_comptime;
            if (!c_comp) {
                anidamiento_control_no_comptime--;
            }
        }
        int celda_bf = polaca_desapilar_salto();
        polaca_poner_destino(celda_bf, polaca_posicion_actual());
    }
#line 3325 "y.tab.c"
break;
case 129:
#line 1658 "src/gramatica.y"
	{
        if (tope_if_comptime > 0) {
            pila_if_comptime[tope_if_comptime - 1].en_else = true;
        }
        int celda_bi = polaca_emitir_celda_vacia(yylineno);
        polaca_emitir_operador("BI", yylineno);
        int celda_bf = polaca_desapilar_salto();
        polaca_poner_destino(celda_bf, polaca_posicion_actual());
        polaca_apilar_salto(celda_bi);
    }
#line 3339 "y.tab.c"
break;
case 132:
#line 1677 "src/gramatica.y"
	{
        if (tope_from > 0) {
            ContextoFrom ctx = pila_from[--tope_from];
            if (anidamiento_control_no_comptime > 0) {
                anidamiento_control_no_comptime--;
            }

            if (!ctx.es_condicional) {
                polaca_emitir_simbolo(ctx.id_control, yylineno);
                polaca_emitir_simbolo(ctx.id_control, yylineno);
                polaca_emitir_simbolo(ctx.cte3_sym, yylineno);
                polaca_emitir_operador(ctx.ascendente ? "+" : "-", yylineno);
                polaca_emitir_operador(":=", yylineno);
            }

            int celda_bi = polaca_emitir_celda_vacia(yylineno);
            polaca_poner_destino(celda_bi, ctx.pos_inicio_prueba);
            polaca_emitir_operador("BI", yylineno);

            if (ctx.celda_bf >= 0) {
                polaca_poner_destino(ctx.celda_bf, polaca_posicion_actual());
            }
        }
    }
#line 3367 "y.tab.c"
break;
case 135:
#line 1710 "src/gramatica.y"
	{
        anidamiento_control_no_comptime++;
        if (tope_from < 32) {
            pila_from[tope_from].es_condicional = true;
            pila_from[tope_from].id_control = NULL;
            pila_from[tope_from].pos_inicio_prueba = polaca_posicion_actual();
            pila_from[tope_from].celda_bf = -1;
            tope_from++;
        }
    }
#line 3381 "y.tab.c"
break;
case 136:
#line 1724 "src/gramatica.y"
	{
        Simbolo *id_sym = buscar_identificador_semantico(obtener_tabla_simbolos(), yystack.l_mark[-6].simbolo->lexema);
        if (!id_sym) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "Variable de control '%s' no declarada o fuera de alcance.", yystack.l_mark[-6].simbolo->lexema);
            id_sym = yystack.l_mark[-6].simbolo;
        } else if (id_sym->uso == USO_VARIABLE_COMPTIME) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "La variable COMPTIME '%s' no puede utilizarse como variable de control del ciclo FROM.", yystack.l_mark[-6].simbolo->lexema);
        } else if (id_sym->uso != USO_VARIABLE && id_sym->uso != USO_PARAMETRO) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "El identificador '%s' no es una variable válida para controlar el ciclo FROM.", yystack.l_mark[-6].simbolo->lexema);
        } else if (id_sym->tipo != TIPO_INTEGER) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "La variable de control '%s' del ciclo FROM debe ser de tipo INTEGER.", yystack.l_mark[-6].simbolo->lexema);
        }

        Simbolo *c1 = yystack.l_mark[-4].simbolo;
        Simbolo *c2 = yystack.l_mark[-2].simbolo;
        Simbolo *c3 = yystack.l_mark[0].simbolo;

        if (c1 && c1->tipo != TIPO_INTEGER) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "La constante inicial del ciclo FROM debe ser de tipo INTEGER.");
        }
        if (c2 && c2->tipo != TIPO_INTEGER) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "La constante final (TO) del ciclo FROM debe ser de tipo INTEGER.");
        }
        if (c3 && c3->tipo != TIPO_INTEGER) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "La constante de paso (BY) del ciclo FROM debe ser de tipo INTEGER.");
        }

        long v1 = c1 ? parsear_valor_entero(c1->lexema) : 0;
        long v2 = c2 ? parsear_valor_entero(c2->lexema) : 0;
        long v3 = c3 ? parsear_valor_entero(c3->lexema) : 1;

        if (c3 && c3->tipo == TIPO_INTEGER && v3 <= 0) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "La constante de paso (BY) del ciclo FROM debe ser un entero positivo mayor que 0.");
        }

        bool asc = (v1 <= v2);

        polaca_emitir_simbolo(id_sym, yylineno);
        polaca_emitir_simbolo(c1, yylineno);
        polaca_emitir_operador(":=", yylineno);

        int pos_prueba = polaca_posicion_actual();

        polaca_emitir_simbolo(id_sym, yylineno);
        polaca_emitir_simbolo(c2, yylineno);
        polaca_emitir_operador(asc ? "<" : ">", yylineno);

        int celda_bf = polaca_emitir_celda_vacia(yylineno);
        polaca_emitir_operador("BF", yylineno);

        anidamiento_control_no_comptime++;
        if (tope_from < 32) {
            pila_from[tope_from].es_condicional = false;
            pila_from[tope_from].id_control = id_sym;
            pila_from[tope_from].cte1_val = v1;
            pila_from[tope_from].cte2_val = v2;
            pila_from[tope_from].cte3_val = v3;
            pila_from[tope_from].cte1_sym = c1;
            pila_from[tope_from].cte2_sym = c2;
            pila_from[tope_from].cte3_sym = c3;
            pila_from[tope_from].ascendente = asc;
            pila_from[tope_from].pos_inicio_prueba = pos_prueba;
            pila_from[tope_from].celda_bf = celda_bf;
            tope_from++;
        }
    }
#line 3451 "y.tab.c"
break;
case 137:
#line 1791 "src/gramatica.y"
	{
        int celda_bf = polaca_emitir_celda_vacia(yylineno);
        polaca_emitir_operador("BF", yylineno);
        if (tope_from > 0) {
            pila_from[tope_from - 1].celda_bf = celda_bf;
        }
    }
#line 3462 "y.tab.c"
break;
case 138:
#line 1799 "src/gramatica.y"
	{ yyerror("Error: Falta identificador (ID) en el encabezado."); yyerrok; }
#line 3467 "y.tab.c"
break;
case 139:
#line 1801 "src/gramatica.y"
	{ yyerror("Error: Falta 'TO' en el encabezado de la iteración."); yyerrok; }
#line 3472 "y.tab.c"
break;
case 140:
#line 1803 "src/gramatica.y"
	{ yyerror("Error: Falta '(' en la condición de la iteración."); yyerrok; }
#line 3477 "y.tab.c"
break;
case 141:
#line 1805 "src/gramatica.y"
	{ if (tope_from > 0) tope_from--; if (anidamiento_control_no_comptime > 0) anidamiento_control_no_comptime--; yyerror("Error: Falta ')' en la condición de la iteración."); yyerrok; }
#line 3482 "y.tab.c"
break;
case 142:
#line 1807 "src/gramatica.y"
	{ yyerror("Error: Falta CTE en el encabezado."); yyerrok; }
#line 3487 "y.tab.c"
break;
case 146:
#line 1821 "src/gramatica.y"
	{
        ultima_condicion_comptime = (yystack.l_mark[-2].info_expr.es_comptime && yystack.l_mark[0].info_expr.es_comptime);
        ultima_condicion_valor = true;
        if (ultima_condicion_comptime) {
            double v1 = (yystack.l_mark[-2].info_expr.tipo == TIPO_SINGLEF) ? yystack.l_mark[-2].info_expr.val_float : (double)yystack.l_mark[-2].info_expr.val_int;
            double v2 = (yystack.l_mark[0].info_expr.tipo == TIPO_SINGLEF) ? yystack.l_mark[0].info_expr.val_float : (double)yystack.l_mark[0].info_expr.val_int;
            if (strcmp(yystack.l_mark[-1].cadena, "<") == 0) ultima_condicion_valor = (v1 < v2);
            else if (strcmp(yystack.l_mark[-1].cadena, ">") == 0) ultima_condicion_valor = (v1 > v2);
            else if (strcmp(yystack.l_mark[-1].cadena, "<=") == 0) ultima_condicion_valor = (v1 <= v2);
            else if (strcmp(yystack.l_mark[-1].cadena, ">=") == 0) ultima_condicion_valor = (v1 >= v2);
            else if (strcmp(yystack.l_mark[-1].cadena, "==") == 0) ultima_condicion_valor = (v1 == v2);
            else if (strcmp(yystack.l_mark[-1].cadena, "!=") == 0) ultima_condicion_valor = (v1 != v2);
        }
        if (yystack.l_mark[-2].info_expr.tipo == TIPO_CLASE || yystack.l_mark[0].info_expr.tipo == TIPO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se permiten comparaciones relacionales sobre objetos.");
        } else if (yystack.l_mark[-2].info_expr.tipo != TIPO_NO_ASIGNADO && yystack.l_mark[0].info_expr.tipo != TIPO_NO_ASIGNADO && yystack.l_mark[-2].info_expr.tipo != yystack.l_mark[0].info_expr.tipo) {
            registrar_error(
                ETAPA_SEMANTICO,
                yylineno,
                "Tipos incompatibles en condición relacional: no se puede comparar entre '%s' y '%s' sin conversión explícita TOSF.",
                tipo_dato_a_string(yystack.l_mark[-2].info_expr.tipo),
                tipo_dato_a_string(yystack.l_mark[0].info_expr.tipo)
            );
        }
        polaca_emitir_operador(yystack.l_mark[-1].cadena, yylineno);
    }
#line 3517 "y.tab.c"
break;
case 147:
#line 1850 "src/gramatica.y"
	{ yyval.cadena = "<"; }
#line 3522 "y.tab.c"
break;
case 148:
#line 1851 "src/gramatica.y"
	{ yyval.cadena = ">"; }
#line 3527 "y.tab.c"
break;
case 149:
#line 1852 "src/gramatica.y"
	{ yyval.cadena = ">="; }
#line 3532 "y.tab.c"
break;
case 150:
#line 1853 "src/gramatica.y"
	{ yyval.cadena = "<="; }
#line 3537 "y.tab.c"
break;
case 151:
#line 1854 "src/gramatica.y"
	{ yyval.cadena = "=="; }
#line 3542 "y.tab.c"
break;
case 152:
#line 1855 "src/gramatica.y"
	{ yyval.cadena = "!="; }
#line 3547 "y.tab.c"
break;
#line 3549 "y.tab.c"
    default:
        break;
    }
    yystack.s_mark -= yym;
    yystate = *yystack.s_mark;
    yystack.l_mark -= yym;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
    yystack.p_mark -= yym;
#endif
    yym = yylhs[yyn];
    if (yystate == 0 && yym == 0)
    {
#if YYDEBUG
        if (yydebug)
        {
            fprintf(stderr, "%s[%d]: after reduction, ", YYDEBUGSTR, yydepth);
#ifdef YYSTYPE_TOSTRING
#if YYBTYACC
            if (!yytrial)
#endif /* YYBTYACC */
                fprintf(stderr, "result is <%s>, ", YYSTYPE_TOSTRING(yystos[YYFINAL], yyval));
#endif
            fprintf(stderr, "shifting from state 0 to final state %d\n", YYFINAL);
        }
#endif
        yystate = YYFINAL;
        *++yystack.s_mark = YYFINAL;
        *++yystack.l_mark = yyval;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
        *++yystack.p_mark = yyloc;
#endif
        if (yychar < 0)
        {
#if YYBTYACC
            do {
            if (yylvp < yylve)
            {
                /* we're currently re-reading tokens */
                yylval = *yylvp++;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                yylloc = *yylpp++;
#endif
                yychar = *yylexp++;
                break;
            }
            if (yyps->save)
            {
                /* in trial mode; save scanner results for future parse attempts */
                if (yylvp == yylvlim)
                {   /* Enlarge lexical value queue */
                    size_t p = (size_t) (yylvp - yylvals);
                    size_t s = (size_t) (yylvlim - yylvals);

                    s += YYLVQUEUEGROWTH;
                    if ((yylexemes = (YYINT *)realloc(yylexemes, s * sizeof(YYINT))) == NULL)
                        goto yyenomem;
                    if ((yylvals   = (YYSTYPE *)realloc(yylvals, s * sizeof(YYSTYPE))) == NULL)
                        goto yyenomem;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                    if ((yylpsns   = (YYLTYPE *)realloc(yylpsns, s * sizeof(YYLTYPE))) == NULL)
                        goto yyenomem;
#endif
                    yylvp   = yylve = yylvals + p;
                    yylvlim = yylvals + s;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                    yylpp   = yylpe = yylpsns + p;
                    yylplim = yylpsns + s;
#endif
                    yylexp  = yylexemes + p;
                }
                *yylexp = (YYINT) YYLEX;
                *yylvp++ = yylval;
                yylve++;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
                *yylpp++ = yylloc;
                yylpe++;
#endif
                yychar = *yylexp++;
                break;
            }
            /* normal operation, no conflict encountered */
#endif /* YYBTYACC */
            yychar = YYLEX;
#if YYBTYACC
            } while (0);
#endif /* YYBTYACC */
            if (yychar < 0) yychar = YYEOF;
#if YYDEBUG
            if (yydebug)
            {
                if ((yys = yyname[YYTRANSLATE(yychar)]) == NULL) yys = yyname[YYUNDFTOKEN];
                fprintf(stderr, "%s[%d]: state %d, reading token %d (%s)\n",
                                YYDEBUGSTR, yydepth, YYFINAL, yychar, yys);
            }
#endif
        }
        if (yychar == YYEOF) goto yyaccept;
        goto yyloop;
    }
    if (((yyn = yygindex[yym]) != 0) && (yyn += yystate) >= 0 &&
            yyn <= YYTABLESIZE && yycheck[yyn] == (YYINT) yystate)
        yystate = yytable[yyn];
    else
        yystate = yydgoto[yym];
#if YYDEBUG
    if (yydebug)
    {
        fprintf(stderr, "%s[%d]: after reduction, ", YYDEBUGSTR, yydepth);
#ifdef YYSTYPE_TOSTRING
#if YYBTYACC
        if (!yytrial)
#endif /* YYBTYACC */
            fprintf(stderr, "result is <%s>, ", YYSTYPE_TOSTRING(yystos[yystate], yyval));
#endif
        fprintf(stderr, "shifting from state %d to state %d\n", *yystack.s_mark, yystate);
    }
#endif
    if (yystack.s_mark >= yystack.s_last && yygrowstack(&yystack) == YYENOMEM) goto yyoverflow;
    *++yystack.s_mark = (YYINT) yystate;
    *++yystack.l_mark = yyval;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
    *++yystack.p_mark = yyloc;
#endif
    goto yyloop;
#if YYBTYACC

    /* Reduction declares that this path is valid. Set yypath and do a full parse */
yyvalid:
    if (yypath) YYABORT;
    while (yyps->save)
    {
        YYParseState *save = yyps->save;
        yyps->save = save->save;
        save->save = yypath;
        yypath = save;
    }
#if YYDEBUG
    if (yydebug)
        fprintf(stderr, "%s[%d]: state %d, CONFLICT trial successful, backtracking to state %d, %d tokens\n",
                        YYDEBUGSTR, yydepth, yystate, yypath->state, (int)(yylvp - yylvals - yypath->lexeme));
#endif
    if (yyerrctx)
    {
        yyFreeState(yyerrctx);
        yyerrctx = NULL;
    }
    yylvp          = yylvals + yypath->lexeme;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
    yylpp          = yylpsns + yypath->lexeme;
#endif
    yylexp         = yylexemes + yypath->lexeme;
    yychar         = YYEMPTY;
    yystack.s_mark = yystack.s_base + (yypath->yystack.s_mark - yypath->yystack.s_base);
    memcpy (yystack.s_base, yypath->yystack.s_base, (size_t) (yystack.s_mark - yystack.s_base + 1) * sizeof(YYINT));
    yystack.l_mark = yystack.l_base + (yypath->yystack.l_mark - yypath->yystack.l_base);
    memcpy (yystack.l_base, yypath->yystack.l_base, (size_t) (yystack.l_mark - yystack.l_base + 1) * sizeof(YYSTYPE));
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
    yystack.p_mark = yystack.p_base + (yypath->yystack.p_mark - yypath->yystack.p_base);
    memcpy (yystack.p_base, yypath->yystack.p_base, (size_t) (yystack.p_mark - yystack.p_base + 1) * sizeof(YYLTYPE));
#endif
    yystate        = yypath->state;
    goto yyloop;
#endif /* YYBTYACC */

yyoverflow:
    YYERROR_CALL("yacc stack overflow");
#if YYBTYACC
    goto yyabort_nomem;
yyenomem:
    YYERROR_CALL("memory exhausted");
yyabort_nomem:
#endif /* YYBTYACC */
    yyresult = 2;
    goto yyreturn;

yyabort:
    yyresult = 1;
    goto yyreturn;

yyaccept:
#if YYBTYACC
    if (yyps->save) goto yyvalid;
#endif /* YYBTYACC */
    yyresult = 0;

yyreturn:
#if defined(YYDESTRUCT_CALL)
    if (yychar != YYEOF && yychar != YYEMPTY)
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
        YYDESTRUCT_CALL("cleanup: discarding token", yychar, &yylval, &yylloc);
#else
        YYDESTRUCT_CALL("cleanup: discarding token", yychar, &yylval);
#endif /* defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED) */

    {
        YYSTYPE *pv;
#if defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED)
        YYLTYPE *pp;

        for (pv = yystack.l_base, pp = yystack.p_base; pv <= yystack.l_mark; ++pv, ++pp)
             YYDESTRUCT_CALL("cleanup: discarding state",
                             yystos[*(yystack.s_base + (pv - yystack.l_base))], pv, pp);
#else
        for (pv = yystack.l_base; pv <= yystack.l_mark; ++pv)
             YYDESTRUCT_CALL("cleanup: discarding state",
                             yystos[*(yystack.s_base + (pv - yystack.l_base))], pv);
#endif /* defined(YYLTYPE) || defined(YYLTYPE_IS_DECLARED) */
    }
#endif /* defined(YYDESTRUCT_CALL) */

#if YYBTYACC
    if (yyerrctx)
    {
        yyFreeState(yyerrctx);
        yyerrctx = NULL;
    }
    while (yyps)
    {
        YYParseState *save = yyps;
        yyps = save->save;
        save->save = NULL;
        yyFreeState(save);
    }
    while (yypath)
    {
        YYParseState *save = yypath;
        yypath = save->save;
        save->save = NULL;
        yyFreeState(save);
    }
#endif /* YYBTYACC */
    yyfreestack(&yystack);
    return (yyresult);
}
