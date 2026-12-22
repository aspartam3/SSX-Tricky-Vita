#ifndef OT_DIRECT_MOVIE_H
#define OT_DIRECT_MOVIE_H
typedef struct {
    int (*want_skip)(void);
    void (*active)(int);
    int (*present)(const unsigned char *,unsigned,unsigned);
} OtDirectCallbacks;
extern int ot_direct_awake;   /* 1: a long video the player chose; the Vita must not go to sleep */
int ot_direct_movie(const char *,const OtDirectCallbacks *);
#endif
