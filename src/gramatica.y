%{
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
%}

%union {
    struct Simbolo *simbolo;
    int val_int;
    int tipo_dato;
    const char *cadena;
    InfoExpr info_expr;
}

%token <simbolo> ID CTE CTE_FLOAT MULT_STRING

%token ASSIGN GE LE EQ NE
%token OUT_OF_RANGE ERROR_LEXICO

%token IF ELSE END_IF BEGIN END POUT RET CLASS FUNCTION INTEGER SINGLEF
%token FROM TO BY REPEAT COMPTIME TOSF EXTENDS

%type <tipo_dato> tipo_dato llamada_con_orden llamada_metodo_con_orden
%type <cadena> operador_relacional
%type <simbolo> constante_con_signo destino_asignacion
%type <info_expr> expresion_aritmetica termino operando operando_base parametro_real

%%

programa:
    ID bloque_declarativo bloque_ejecutable ';'
    {
    }
  | ID bloque_declarativo bloque_ejecutable 
    { yyerror("Error: Falta el delimitador ; al final del bloque ejecutable."); yyerrok; }
  | ID bloque_declarativo BEGIN lista_ejecutables
    { yyerror("Error: Falta el delimitador END al final del bloque ejecutable."); yyerrok; }
  | bloque_declarativo bloque_ejecutable ';'
    { yyerror("Error: Falta el nombre del programa al inicio."); yyerrok; }
;

bloque_declarativo:
    lista_declaraciones
  |
;

lista_declaraciones:
    lista_declaraciones declaracion
  | declaracion
;

declaracion:
    declaracion_variable ';'
  | declaracion_funcion ';'
  | declaracion_clase ';'
  | declaracion_objeto ';'
  | declaracion_comptime ';'
;

declaracion_comptime:
    COMPTIME tipo_dato lista_variables
    {
        for (int i = 0; i < cant_vars_declaradas; i++) {
            declarar_identificador(
                obtener_tabla_simbolos(),
                lista_vars_declaradas[i]->lexema,
                ID,
                $2,
                USO_VARIABLE_COMPTIME,
                yylineno
            );
        }
        cant_vars_declaradas = 0;
    }
  | COMPTIME lista_variables
    { yyerror("Error: Falta el tipo de dato en la declaración COMPTIME."); yyerrok; }
;

tipo_dato:
    INTEGER { $$ = TIPO_INTEGER; }
  | SINGLEF { $$ = TIPO_SINGLEF; }
;

declaracion_variable:
    tipo_dato lista_variables
    {
        for (int i = 0; i < cant_vars_declaradas; i++) {
            declarar_identificador(
                obtener_tabla_simbolos(),
                lista_vars_declaradas[i]->lexema,
                ID,
                $1,
                USO_VARIABLE,
                yylineno
            );
            if (clase_actual_declaracion != NULL && tope_fn_decl == fn_depth_en_clase) {
                AtributoClase *at = calloc(1, sizeof(AtributoClase));
                at->nombre = strdup(lista_vars_declaradas[i]->lexema);
                at->tipo = $1;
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
;

lista_variables:
    lista_variables ',' ID
    {
        if (cant_vars_declaradas < 64) {
            lista_vars_declaradas[cant_vars_declaradas++] = $3;
        }
    }
  | ID
    {
        cant_vars_declaradas = 0;
        if (cant_vars_declaradas < 64) {
            lista_vars_declaradas[cant_vars_declaradas++] = $1;
        }
    }
;

declaracion_objeto:
    ID lista_variables
    {
        Simbolo *cls = $1 ? buscar_identificador_semantico(obtener_tabla_simbolos(), $1->lexema) : NULL;
        if (!cls || cls->uso != USO_CLASE) {
            registrar_error(
                ETAPA_SEMANTICO,
                yylineno,
                "La clase '%s' no está declarada o no es una clase válida.",
                $1 ? $1->lexema : "?"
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
            } else if (obj && $1) {
                obj->tipo_clase = strdup($1->lexema);
            }
        }
        cant_vars_declaradas = 0;
    }
;

declaracion_funcion:
    encabezado_funcion lista_parametros ')' bloque_declarativo bloque_ejecutable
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
  | encabezado_funcion_sin_kw lista_parametros ')' bloque_ejecutable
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
  | tipo_dato FUNCTION error '(' lista_parametros ')' bloque_declarativo bloque_ejecutable
    { yyerror("Error: Falta el nombre (identificador) de la función."); yyerrok; }
  | tipo_dato FUNCTION ID '(' ')' bloque_declarativo bloque_ejecutable
    { yyerror("Error: Faltan los parametros de la función."); yyerrok; }
;

encabezado_funcion:
    tipo_dato FUNCTION ID '('
    {
        Simbolo *fn = declarar_identificador(
            obtener_tabla_simbolos(),
            $3->lexema,
            ID,
            $1,
            USO_FUNCION,
            yylineno
        );
        if (fn) {
            fn->tipo_retorno = $1;
        }
        if (tope_fn_decl < 32) {
            pila_fn_decl[tope_fn_decl] = fn;
            pila_fn_tiene_ret[tope_fn_decl] = false;
            tope_fn_decl++;
        }
        entrar_ambito($3->lexema);
        Polaca *pf = crear_polaca(fn ? fn->lexema : $3->lexema);
        polaca_apilar_actual(pf);
    }
;

encabezado_funcion_sin_kw:
    tipo_dato ID '('
    {
        Simbolo *fn = declarar_identificador(
            obtener_tabla_simbolos(),
            $2->lexema,
            ID,
            $1,
            USO_FUNCION,
            yylineno
        );
        if (fn) {
            fn->tipo_retorno = $1;
        }
        if (tope_fn_decl < 32) {
            pila_fn_decl[tope_fn_decl] = fn;
            pila_fn_tiene_ret[tope_fn_decl] = false;
            tope_fn_decl++;
        }
        entrar_ambito($2->lexema);
        Polaca *pf = crear_polaca(fn ? fn->lexema : $2->lexema);
        polaca_apilar_actual(pf);
    }
;

lista_parametros:
    lista_parametros ',' parametro
  | lista_parametros parametro
    { yyerror("Error: Falta de ',' en declaración de parámetros."); yyerrok; }
  | parametro
;

parametro:
    tipo_dato ID
    {
        declarar_identificador(
            obtener_tabla_simbolos(),
            $2->lexema,
            ID,
            $1,
            USO_PARAMETRO,
            yylineno
        );
        if (tope_fn_decl > 0 && pila_fn_decl[tope_fn_decl - 1] != NULL) {
            Simbolo *fn = pila_fn_decl[tope_fn_decl - 1];
            ParametroFormal *pf = calloc(1, sizeof(ParametroFormal));
            pf->nombre = strdup($2->lexema);
            pf->tipo = $1;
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
  | COMPTIME tipo_dato ID
    {
        declarar_identificador(
            obtener_tabla_simbolos(),
            $3->lexema,
            ID,
            $2,
            USO_PARAMETRO,
            yylineno
        );
        if (tope_fn_decl > 0 && pila_fn_decl[tope_fn_decl - 1] != NULL) {
            Simbolo *fn = pila_fn_decl[tope_fn_decl - 1];
            ParametroFormal *pf = calloc(1, sizeof(ParametroFormal));
            pf->nombre = strdup($3->lexema);
            pf->tipo = $2;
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
  | tipo_dato
    { yyerror("Error: Falta el nombre del parámetro formal en la función."); yyerrok; }
;

declaracion_clase:
    CLASS ID {
        Simbolo *cls = declarar_identificador(
            obtener_tabla_simbolos(),
            $2->lexema,
            CLASS,
            TIPO_CLASE,
            USO_CLASE,
            yylineno
        );
        clase_actual_declaracion = cls;
        fn_depth_en_clase = tope_fn_decl;
        entrar_ambito($2->lexema);
    } codigo_clase encabezado_clase miembros_clase END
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
;

codigo_clase:
    ID
    {
        if (clase_actual_declaracion != NULL) {
            clase_actual_declaracion->codigo_clase = strdup($1->lexema);
        }
    }
  | { yyerror("Error: Ausencia del código en la declaración de la clase."); yyerrok; }
;

lista_clase:
    lista_clase ',' ID
    {
        if (cant_padres_declarados < 16) {
            lista_padres_declarados[cant_padres_declarados++] = strdup($3->lexema);
        }
    }
  | ID
    {
        cant_padres_declarados = 0;
        if (cant_padres_declarados < 16) {
            lista_padres_declarados[cant_padres_declarados++] = strdup($1->lexema);
        }
    }
;

encabezado_clase:
    BEGIN
    {
        cant_padres_declarados = 0;
    }
  | EXTENDS lista_clase BEGIN
    {
        registrar_padres_clase(clase_actual_declaracion, yylineno);
    }
  | EXTENDS BEGIN
    { yyerror("Error: Ausencia de nombre o lista de clases después de extends."); yyerrok; }
;

miembros_clase:
    miembros_clase miembro
  | miembro
;

miembro:
    declaracion_variable ';'
  | declaracion_funcion ';'
  | sentencia_extends ';'
;

sentencia_extends:
    EXTENDS lista_clase
    {
        registrar_padres_clase(clase_actual_declaracion, yylineno);
    }
;

bloque_ejecutable:
    BEGIN lista_ejecutables END
  | error lista_ejecutables END 
    { yyerror("Error: Falta de delimitador de sentencias ejecutables BEGIN."); yyerrok; }
;

lista_ejecutables:
    lista_ejecutables sentencia ';'
  | sentencia ';'
  | lista_ejecutables error ';'
    { yyerror("Error: Sentencia mal formada. Se omitió hasta el ';'."); yyerrok; }
  | error ';'
    { yyerror("Error: Sentencia mal formada. Se omitió hasta el ';'."); yyerrok; }
;

sentencia:
    asignacion
  | if_sentencia
  | iteracion
  | impresion
  | sentencia_retorno
;

sentencia_retorno:
    RET '(' expresion_aritmetica ')'
    {
        if (tope_fn_decl == 0) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "La sentencia RET solo puede utilizarse dentro de una función.");
        } else {
            pila_fn_tiene_ret[tope_fn_decl - 1] = true;
            Simbolo *fn = pila_fn_decl[tope_fn_decl - 1];
            TipoDato esperado = fn ? ((fn->tipo_retorno != TIPO_NO_ASIGNADO) ? fn->tipo_retorno : fn->tipo) : TIPO_NO_ASIGNADO;
            if (esperado != TIPO_NO_ASIGNADO && $3.tipo != TIPO_NO_ASIGNADO && esperado != $3.tipo) {
                registrar_error(
                    ETAPA_SEMANTICO,
                    yylineno,
                    "Incompatibilidad de tipos en RET: la función '%s' espera '%s' pero se retornó '%s'.",
                    fn->nombre_original ? fn->nombre_original : fn->lexema,
                    tipo_dato_a_string(esperado),
                    tipo_dato_a_string($3.tipo)
                );
            }
        }
        polaca_emitir_operador("RET", yylineno);
    }
  | RET '(' ')'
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
;

asignacion:
    destino_asignacion ASSIGN expresion_aritmetica
    {
        Simbolo *dest = $1;
        if (dest != NULL) {
            validar_asignacion_completa(dest, $3, yylineno);
        }
        polaca_emitir_operador(":=", yylineno);
    }
  | destino_asignacion '=' expresion_aritmetica
    { yyerror("Error: Uso del símbolo '=' donde debe usarse ':='."); yyerrok; }
;

destino_asignacion:
    ID
    {
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), $1->lexema);
        if (s == NULL) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "Variable o identificador '%s' no declarado o fuera de alcance.", $1->lexema);
            s = $1;
        } else if (s->uso == USO_FUNCION || s->uso == USO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se puede asignar a '%s' porque no es una variable u objeto.", $1->lexema);
        }
        polaca_emitir_simbolo(s, yylineno);
        $$ = s;
    }
  | ID '.' ID
    {
        registrar_error(
            ETAPA_SEMANTICO,
            yylineno,
            "El acceso a atributos por nombre ('%s.%s') no está permitido (Tema 29); utilice acceso posicional '%s[indice]'.",
            $1->lexema,
            $3->lexema,
            $1->lexema
        );
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), $1->lexema);
        if (s == NULL) {
            s = $1;
        }
        $$ = s;
    }
  | ID '[' expresion_aritmetica ']'
    {
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), $1->lexema);
        if (s == NULL) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "Variable o identificador '%s' no declarado o fuera de alcance.", $1->lexema);
            s = $1;
        } else if (s->uso != USO_OBJETO) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "El identificador '%s' no es un objeto válido para acceso posicional.", $1->lexema);
        }
        polaca_emitir_simbolo(s, yylineno);
        polaca_emitir_operador("[]", yylineno);

        Simbolo *res_sym = s;
        if (s && s->uso == USO_OBJETO && s->tipo_clase) {
            Simbolo *cls = buscar_clase_por_tipo(obtener_tabla_simbolos(), s->tipo_clase);
            if (cls) {
                if ($3.tipo != TIPO_INTEGER && $3.tipo != TIPO_NO_ASIGNADO) {
                    registrar_error(ETAPA_SEMANTICO, yylineno, "El índice de acceso posicional del objeto '%s' debe ser INTEGER.", $1->lexema);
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
                    } else if ($3.es_comptime) {
                        long idx = $3.val_int;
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
        $$ = res_sym;
    }
;

impresion:
    POUT '(' expresion_aritmetica ')'
    {
        if ($3.tipo == TIPO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se puede imprimir directamente un objeto con POUT.");
        }
        polaca_emitir_operador("POUT", yylineno);
    }
  | POUT '(' MULT_STRING ')'
    {
        polaca_emitir_simbolo($3, yylineno);
        polaca_emitir_operador("POUT", yylineno);
    }
  | POUT '(' ')'
    { yyerror("Error: Falta argumento en sentencia pout."); yyerrok; }
  | POUT error
    { yyerror("Error: Falta argumento en sentencia pout."); yyerrok; }
;

expresion_aritmetica:
    expresion_aritmetica '+' termino
    {
        polaca_emitir_operador("+", yylineno);
        $$.simbolo_ref = NULL;
        $$.tipo = ($1.tipo == TIPO_SINGLEF || $3.tipo == TIPO_SINGLEF) ? TIPO_SINGLEF : TIPO_INTEGER;
        if ($1.tipo == TIPO_CLASE || $3.tipo == TIPO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se permiten operaciones aritméticas sobre objetos.");
        } else if ($1.tipo != TIPO_NO_ASIGNADO && $3.tipo != TIPO_NO_ASIGNADO && $1.tipo != $3.tipo) {
            registrar_error(
                ETAPA_SEMANTICO,
                yylineno,
                "Tipos incompatibles en operación aritmética: no se puede operar entre '%s' y '%s' sin conversión explícita TOSF.",
                tipo_dato_a_string($1.tipo),
                tipo_dato_a_string($3.tipo)
            );
        }
        if ($1.es_comptime && $3.es_comptime) {
            $$.es_comptime = true;
            if ($$.tipo == TIPO_INTEGER) {
                $$.val_int = $1.val_int + $3.val_int;
                $$.val_float = (double)$$.val_int;
            } else {
                $$.val_float = $1.val_float + $3.val_float;
                $$.val_int = (long)$$.val_float;
            }
        } else {
            $$.es_comptime = false;
        }
    }
  | expresion_aritmetica '-' termino
    {
        polaca_emitir_operador("-", yylineno);
        $$.simbolo_ref = NULL;
        $$.tipo = ($1.tipo == TIPO_SINGLEF || $3.tipo == TIPO_SINGLEF) ? TIPO_SINGLEF : TIPO_INTEGER;
        if ($1.tipo == TIPO_CLASE || $3.tipo == TIPO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se permiten operaciones aritméticas sobre objetos.");
        } else if ($1.tipo != TIPO_NO_ASIGNADO && $3.tipo != TIPO_NO_ASIGNADO && $1.tipo != $3.tipo) {
            registrar_error(
                ETAPA_SEMANTICO,
                yylineno,
                "Tipos incompatibles en operación aritmética: no se puede operar entre '%s' y '%s' sin conversión explícita TOSF.",
                tipo_dato_a_string($1.tipo),
                tipo_dato_a_string($3.tipo)
            );
        }
        if ($1.es_comptime && $3.es_comptime) {
            $$.es_comptime = true;
            if ($$.tipo == TIPO_INTEGER) {
                $$.val_int = $1.val_int - $3.val_int;
                $$.val_float = (double)$$.val_int;
            } else {
                $$.val_float = $1.val_float - $3.val_float;
                $$.val_int = (long)$$.val_float;
            }
        } else {
            $$.es_comptime = false;
        }
    }
  | expresion_aritmetica '+' error 
    { yyerror("Error: Falta operando en la expresión después de '+'."); yyerrok; $$.es_comptime = false; }
  | expresion_aritmetica '-' error 
    { yyerror("Error: Falta operando en la expresión después de '-'."); yyerrok; $$.es_comptime = false; }
  | termino
    {
        $$ = $1;
    }
;

termino:
    termino '*' operando
    {
        polaca_emitir_operador("*", yylineno);
        $$.simbolo_ref = NULL;
        $$.tipo = ($1.tipo == TIPO_SINGLEF || $3.tipo == TIPO_SINGLEF) ? TIPO_SINGLEF : TIPO_INTEGER;
        if ($1.tipo == TIPO_CLASE || $3.tipo == TIPO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se permiten operaciones aritméticas sobre objetos.");
        } else if ($1.tipo != TIPO_NO_ASIGNADO && $3.tipo != TIPO_NO_ASIGNADO && $1.tipo != $3.tipo) {
            registrar_error(
                ETAPA_SEMANTICO,
                yylineno,
                "Tipos incompatibles en operación aritmética: no se puede operar entre '%s' y '%s' sin conversión explícita TOSF.",
                tipo_dato_a_string($1.tipo),
                tipo_dato_a_string($3.tipo)
            );
        }
        if ($1.es_comptime && $3.es_comptime) {
            $$.es_comptime = true;
            if ($$.tipo == TIPO_INTEGER) {
                $$.val_int = $1.val_int * $3.val_int;
                $$.val_float = (double)$$.val_int;
            } else {
                $$.val_float = $1.val_float * $3.val_float;
                $$.val_int = (long)$$.val_float;
            }
        } else {
            $$.es_comptime = false;
        }
    }
  | termino '/' operando
    {
        polaca_emitir_operador("/", yylineno);
        $$.simbolo_ref = NULL;
        $$.tipo = ($1.tipo == TIPO_SINGLEF || $3.tipo == TIPO_SINGLEF) ? TIPO_SINGLEF : TIPO_INTEGER;
        if ($1.tipo == TIPO_CLASE || $3.tipo == TIPO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se permiten operaciones aritméticas sobre objetos.");
        } else if ($1.tipo != TIPO_NO_ASIGNADO && $3.tipo != TIPO_NO_ASIGNADO && $1.tipo != $3.tipo) {
            registrar_error(
                ETAPA_SEMANTICO,
                yylineno,
                "Tipos incompatibles en operación aritmética: no se puede operar entre '%s' y '%s' sin conversión explícita TOSF.",
                tipo_dato_a_string($1.tipo),
                tipo_dato_a_string($3.tipo)
            );
        }
        if ($1.es_comptime && $3.es_comptime) {
            if (($$.tipo == TIPO_INTEGER && $3.val_int == 0) || ($$.tipo == TIPO_SINGLEF && $3.val_float == 0.0)) {
                registrar_error(ETAPA_SEMANTICO, yylineno, "División por cero en evaluación de expresión COMPTIME.");
                $$.es_comptime = false;
            } else {
                $$.es_comptime = true;
                if ($$.tipo == TIPO_INTEGER) {
                    $$.val_int = $1.val_int / $3.val_int;
                    $$.val_float = (double)$$.val_int;
                } else {
                    $$.val_float = $1.val_float / $3.val_float;
                    $$.val_int = (long)$$.val_float;
                }
            }
        } else {
            $$.es_comptime = false;
        }
    }
  | termino '*' error 
    { yyerror("Error: Falta operando en la expresión después de '*'."); yyerrok; $$.es_comptime = false; }
  | termino '/' error 
    { yyerror("Error: Falta operando en la expresión después de '/'."); yyerrok; $$.es_comptime = false; }
  | operando
    {
        $$ = $1;
    }
;

operando:
    operando_base
    {
        $$ = $1;
    }
  | ID '=' '(' {
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), $1->lexema);
        if (s == NULL) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "Variable o identificador '%s' no declarado o fuera de alcance.", $1->lexema);
            s = $1;
        } else if (s->uso == USO_FUNCION || s->uso == USO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se puede asignar a '%s' porque no es una variable u objeto.", $1->lexema);
        }
        polaca_emitir_simbolo(s, yylineno);
    } expresion_aritmetica ')'
    {
        polaca_emitir_operador(":=", yylineno);
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), $1->lexema);
        validar_asignacion_completa(s, $5, yylineno);
        emitir_valor_comptime_o_simbolo(s ? s : $1, yylineno);
        $$.es_comptime = false;
        $$.simbolo_ref = s;
        $$.tipo = s ? s->tipo : $5.tipo;
    }
;

operando_base:
    ID
    {
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), $1->lexema);
        if (s == NULL) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "Variable o identificador '%s' no declarado o fuera de alcance.", $1->lexema);
            s = $1;
        } else if (s->uso == USO_FUNCION || s->uso == USO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se puede utilizar '%s' como operando porque no es una variable u objeto.", $1->lexema);
        }
        $$.simbolo_ref = s;
        $$.tipo = s ? s->tipo : TIPO_NO_ASIGNADO;
        if (s != NULL && s->uso == USO_VARIABLE_COMPTIME) {
            if (!s->valor_comptime_valido) {
                registrar_error(ETAPA_SEMANTICO, yylineno, "La variable COMPTIME '%s' se utiliza antes de haber sido inicializada.", $1->lexema);
                $$.es_comptime = false;
                polaca_emitir_simbolo(s, yylineno);
            } else {
                $$.es_comptime = true;
                $$.val_int = s->valor_int;
                $$.val_float = s->valor_float;
                emitir_valor_comptime_o_simbolo(s, yylineno);
            }
        } else {
            $$.es_comptime = false;
            polaca_emitir_simbolo(s, yylineno);
        }
    }
  | ID '.' ID
    {
        registrar_error(
            ETAPA_SEMANTICO,
            yylineno,
            "El acceso a atributos por nombre ('%s.%s') no está permitido (Tema 29); utilice acceso posicional '%s[indice]'.",
            $1->lexema,
            $3->lexema,
            $1->lexema
        );
        $$.es_comptime = false;
        $$.simbolo_ref = NULL;
        $$.tipo = TIPO_NO_ASIGNADO;
    }
  | ID '[' expresion_aritmetica ']'
    {
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), $1->lexema);
        if (s == NULL) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "Variable o identificador '%s' no declarado o fuera de alcance.", $1->lexema);
            s = $1;
        } else if (s->uso != USO_OBJETO) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "El identificador '%s' no es un objeto válido para acceso posicional.", $1->lexema);
        }
        polaca_emitir_simbolo(s ? s : $1, yylineno);
        polaca_emitir_operador("[]", yylineno);
        $$.es_comptime = false;
        $$.simbolo_ref = s;
        $$.tipo = TIPO_NO_ASIGNADO;

        if (s && s->uso == USO_OBJETO && s->tipo_clase) {
            Simbolo *cls = buscar_clase_por_tipo(obtener_tabla_simbolos(), s->tipo_clase);
            if (cls) {
                if ($3.tipo != TIPO_INTEGER && $3.tipo != TIPO_NO_ASIGNADO) {
                    registrar_error(ETAPA_SEMANTICO, yylineno, "El índice de acceso posicional del objeto '%s' debe ser INTEGER.", $1->lexema);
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
                    } else if ($3.es_comptime) {
                        long idx = $3.val_int;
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
                            $$.tipo = attrs[idx]->tipo;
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
                            $$.tipo = tipo_comun;
                        }
                    }
                }
            }
        }
    }
  | llamada_con_orden
    {
        $$.es_comptime = false;
        $$.simbolo_ref = NULL;
        $$.tipo = $1;
    }
  | llamada_metodo_con_orden
    {
        $$.es_comptime = false;
        $$.simbolo_ref = NULL;
        $$.tipo = $1;
    }
  | TOSF '(' expresion_aritmetica ')'
    {
        polaca_emitir_operador("TOSF", yylineno);
        $$.es_comptime = $3.es_comptime;
        $$.tipo = TIPO_SINGLEF;
        $$.val_float = $3.es_comptime ? (double)$3.val_int : 0.0;
        $$.val_int = (long)$$.val_float;
        $$.simbolo_ref = NULL;
    }
  | constante_con_signo
    {
        if ($1 != NULL) {
            polaca_emitir_simbolo($1, yylineno);
            $$.es_comptime = true;
            $$.simbolo_ref = $1;
            $$.tipo = $1->tipo;
            if ($1->tipo == TIPO_INTEGER) {
                $$.val_int = parsear_valor_entero($1->lexema);
                $$.val_float = (double)$$.val_int;
            } else {
                $$.val_float = parsear_valor_float($1->lexema);
                $$.val_int = (long)$$.val_float;
            }
        } else {
            $$.es_comptime = false;
            $$.simbolo_ref = NULL;
            $$.tipo = TIPO_NO_ASIGNADO;
        }
    }
;

llamada_con_orden:
    llamada_encabezado parametros_reales ')' orden_evaluacion
    {
        $$ = finalizar_invocacion_con_orden();
    }
  | llamada_encabezado parametros_reales ')'
    { yyerror("Error: Falta el orden de evaluación de parámetros entre '[' y ']'."); yyerrok; $$ = TIPO_NO_ASIGNADO; }
;

llamada_encabezado:
    ID '('
    {
        iniciar_invocacion($1->lexema, yylineno);
    }
;

llamada_metodo_con_orden:
    llamada_metodo_encabezado parametros_reales ')' orden_evaluacion
    {
        $$ = finalizar_invocacion_con_orden();
    }
  | llamada_metodo_encabezado parametros_reales ')'
    { yyerror("Error: Falta el orden de evaluación de parámetros entre '[' y ']'."); yyerrok; $$ = TIPO_NO_ASIGNADO; }
;

llamada_metodo_encabezado:
    ID '.' ID '('
    {
        Simbolo *metodo_sym = NULL;
        Simbolo *cls_metodo = NULL;
        bool error_reportado = false;
        Simbolo *obj = buscar_identificador_semantico(obtener_tabla_simbolos(), $1->lexema);
        if (!obj || obj->uso != USO_OBJETO) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "El identificador '%s' no es un objeto válido.", $1->lexema);
            error_reportado = true;
        } else if (obj->tipo_clase) {
            Simbolo *cls = buscar_clase_por_tipo(obtener_tabla_simbolos(), obj->tipo_clase);
            if (cls) {
                ResultadoBusquedaMiembro res_m;
                if (resolver_miembro_herencia(obtener_tabla_simbolos(), cls, $3->lexema, yylineno, &res_m)) {
                    if (res_m.uso == USO_FUNCION) {
                        metodo_sym = res_m.simbolo_metodo;
                        cls_metodo = res_m.simbolo_clase_origen;
                    } else {
                        registrar_error(ETAPA_SEMANTICO, yylineno, "El miembro '%s' de la clase '%s' no es un método invocable.", $3->lexema, cls->nombre_original ? cls->nombre_original : obj->tipo_clase);
                        error_reportado = true;
                    }
                } else {
                    error_reportado = true;
                }
            }
        }
        iniciar_invocacion_simbolo(metodo_sym, (obj && obj->uso == USO_OBJETO) ? obj : NULL, cls_metodo, error_reportado, $3->lexema, yylineno);
    }
;

orden_evaluacion:
    '[' lista_enteros ']'
  | '[' error ']'
    { yyerror("Error: Falta el orden de evaluación de parámetros entre '[' y ']'."); yyerrok; }
;

lista_enteros:
    lista_enteros ',' CTE
    {
        long val = parsear_valor_entero($3 ? $3->lexema : "0");
        agregar_orden_invocacion((int)val);
    }
  | lista_enteros ',' constante_invalida
  | CTE
    {
        long val = parsear_valor_entero($1 ? $1->lexema : "0");
        agregar_orden_invocacion((int)val);
    }
  | constante_invalida
;

parametros_reales:
    lista_parametros_reales
;

lista_parametros_reales:
    lista_parametros_reales ',' parametro_real_item
  | parametro_real_item
;

parametro_real_item:
    iniciar_parametro parametro_real
    {
        if (tope_invocaciones > 0) {
            Invocacion *inv = &pila_invocaciones[tope_invocaciones - 1];
            Polaca *p = obtener_polaca_actual();
            polaca_desapilar_actual();
            if (inv->cant_args < 16) {
                inv->args_polaca[inv->cant_args] = p;
                inv->args_comptime[inv->cant_args] = $2.es_comptime;
                inv->cant_args++;
            }
        }
    }
;

iniciar_parametro:
    /* empty */
    {
        Polaca *p = crear_polaca("param_tmp");
        polaca_apilar_actual(p);
    }
;

parametro_real:
    expresion_aritmetica
    {
        $$ = $1;
    }
  | ID '=' {
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), $1->lexema);
        if (s == NULL) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "Variable o identificador '%s' no declarado o fuera de alcance.", $1->lexema);
            s = $1;
        } else if (s->uso == USO_FUNCION || s->uso == USO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se puede asignar a '%s' porque no es una variable u objeto.", $1->lexema);
        }
        polaca_emitir_simbolo(s, yylineno);
    } expresion_aritmetica
    {
        polaca_emitir_operador(":=", yylineno);
        Simbolo *s = buscar_identificador_semantico(obtener_tabla_simbolos(), $1->lexema);
        validar_asignacion_completa(s, $4, yylineno);
        emitir_valor_comptime_o_simbolo(s ? s : $1, yylineno);
        $$.es_comptime = false;
        $$.tipo = $4.tipo;
        $$.simbolo_ref = s;
    }
;

constante_invalida:
    OUT_OF_RANGE
    { cant_errores++; }
  | ERROR_LEXICO
    { cant_errores++; }
;

constante_con_signo:
    CTE
    {
        if ($1 != NULL && parsear_valor_entero($1->lexema) > 32767) {
            registrar_error(ETAPA_LEXICO, yylineno, "Constante entera positiva '%s' fuera del rango de 16 bits con signo [-32768..32767].", $1->lexema);
        }
        $$ = $1;
    }
  | CTE_FLOAT
    {
        $$ = $1;
    }
  | '+' CTE
    {
        if ($2 != NULL && parsear_valor_entero($2->lexema) > 32767) {
            registrar_error(ETAPA_LEXICO, yylineno, "Constante entera positiva '+%s' fuera del rango de 16 bits con signo [-32768..32767].", $2->lexema);
        }
        $$ = $2;
    }
  | '+' CTE_FLOAT
    {
        $$ = $2;
    }
  | '-' CTE
    {
        $$ = ($2 != NULL) ? cambiar_signo_constante($2, -1) : NULL;
    }
  | '-' CTE_FLOAT
    {
        $$ = ($2 != NULL) ? cambiar_signo_constante($2, -1) : NULL;
    }
  | constante_invalida
    {
        $$ = NULL;
    }
  | '+' constante_invalida
    {
        $$ = NULL;
    }
  | '-' constante_invalida
    {
        $$ = NULL;
    }
;

if_sentencia:
    if_encabezado bloque_if fin_if
  | if_encabezado bloque_if error
    { yyerror("Error: Estructura IF mal cerrada (posiblemente falta END_IF o el delimitador ';')."); yyerrok; }
  | IF condicion ')' bloque_if fin_if
    { yyerror("Error: Falta '(' en la condición de selección."); yyerrok; }
  | IF '(' condicion bloque_if fin_if
    { yyerror("Error: Falta ')' en la condición de selección."); yyerrok; }
;

if_encabezado:
    IF '(' condicion ')'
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
;

fin_if:
    else_encabezado bloque_if END_IF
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
  | END_IF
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
;

else_encabezado:
    ELSE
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
;

bloque_if:
    bloque_ejecutable
  | sentencia ';'
;

iteracion:
    encabezado_iteracion REPEAT cuerpo_iteracion  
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
;

asignador_from:
    ASSIGN
  | '='
;

from_cond_inicio:
    FROM '('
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
;

encabezado_iteracion:
    FROM ID asignador_from constante_con_signo TO constante_con_signo BY constante_con_signo
    {
        Simbolo *id_sym = buscar_identificador_semantico(obtener_tabla_simbolos(), $2->lexema);
        if (!id_sym) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "Variable de control '%s' no declarada o fuera de alcance.", $2->lexema);
            id_sym = $2;
        } else if (id_sym->uso == USO_VARIABLE_COMPTIME) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "La variable COMPTIME '%s' no puede utilizarse como variable de control del ciclo FROM.", $2->lexema);
        } else if (id_sym->uso != USO_VARIABLE && id_sym->uso != USO_PARAMETRO) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "El identificador '%s' no es una variable válida para controlar el ciclo FROM.", $2->lexema);
        } else if (id_sym->tipo != TIPO_INTEGER) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "La variable de control '%s' del ciclo FROM debe ser de tipo INTEGER.", $2->lexema);
        }

        Simbolo *c1 = $4;
        Simbolo *c2 = $6;
        Simbolo *c3 = $8;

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
  | from_cond_inicio condicion ')'
    {
        int celda_bf = polaca_emitir_celda_vacia(yylineno);
        polaca_emitir_operador("BF", yylineno);
        if (tope_from > 0) {
            pila_from[tope_from - 1].celda_bf = celda_bf;
        }
    }
  | FROM asignador_from constante_con_signo TO constante_con_signo BY constante_con_signo
    { yyerror("Error: Falta identificador (ID) en el encabezado."); yyerrok; }
  | FROM ID asignador_from constante_con_signo constante_con_signo
    { yyerror("Error: Falta 'TO' en el encabezado de la iteración."); yyerrok; }
  | FROM condicion ')'
    { yyerror("Error: Falta '(' en la condición de la iteración."); yyerrok; }
  | from_cond_inicio condicion
    { if (tope_from > 0) tope_from--; if (anidamiento_control_no_comptime > 0) anidamiento_control_no_comptime--; yyerror("Error: Falta ')' en la condición de la iteración."); yyerrok; }
  | FROM ID asignador_from TO
    { yyerror("Error: Falta CTE en el encabezado."); yyerrok; }
;

cuerpo_iteracion:
    bloque_o_sentencia
;

bloque_o_sentencia:
    bloque_ejecutable
  | sentencia
;

condicion:
    expresion_aritmetica operador_relacional expresion_aritmetica
    {
        ultima_condicion_comptime = ($1.es_comptime && $3.es_comptime);
        ultima_condicion_valor = true;
        if (ultima_condicion_comptime) {
            double v1 = ($1.tipo == TIPO_SINGLEF) ? $1.val_float : (double)$1.val_int;
            double v2 = ($3.tipo == TIPO_SINGLEF) ? $3.val_float : (double)$3.val_int;
            if (strcmp($2, "<") == 0) ultima_condicion_valor = (v1 < v2);
            else if (strcmp($2, ">") == 0) ultima_condicion_valor = (v1 > v2);
            else if (strcmp($2, "<=") == 0) ultima_condicion_valor = (v1 <= v2);
            else if (strcmp($2, ">=") == 0) ultima_condicion_valor = (v1 >= v2);
            else if (strcmp($2, "==") == 0) ultima_condicion_valor = (v1 == v2);
            else if (strcmp($2, "!=") == 0) ultima_condicion_valor = (v1 != v2);
        }
        if ($1.tipo == TIPO_CLASE || $3.tipo == TIPO_CLASE) {
            registrar_error(ETAPA_SEMANTICO, yylineno, "No se permiten comparaciones relacionales sobre objetos.");
        } else if ($1.tipo != TIPO_NO_ASIGNADO && $3.tipo != TIPO_NO_ASIGNADO && $1.tipo != $3.tipo) {
            registrar_error(
                ETAPA_SEMANTICO,
                yylineno,
                "Tipos incompatibles en condición relacional: no se puede comparar entre '%s' y '%s' sin conversión explícita TOSF.",
                tipo_dato_a_string($1.tipo),
                tipo_dato_a_string($3.tipo)
            );
        }
        polaca_emitir_operador($2, yylineno);
    }
;

operador_relacional:
    '<'  { $$ = "<"; }
  | '>'  { $$ = ">"; }
  | GE   { $$ = ">="; }
  | LE   { $$ = "<="; }
  | EQ   { $$ = "=="; }
  | NE   { $$ = "!="; }
;

%%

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