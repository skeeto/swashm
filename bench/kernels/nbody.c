#include "common.h"
#define NB 5
typedef struct { f64 x, y, z, vx, vy, vz, m; } Body;
static Body bodies[NB];
static f64 fsqrt(f64 x) { return __builtin_sqrt(x); }
EXPORT u32 run(i32 n)
{
    for (int i = 0; i < NB; i++) { bodies[i] = (Body){ i*1.1, i*0.7-1, i*0.3, 0.01*i, -0.02*i, 0.005, 1.0 + i }; }
    f64 dt = 0.01;
    for (i32 s = 0; s < n; s++) {
        for (int i = 0; i < NB; i++) for (int j = i + 1; j < NB; j++) {
            f64 dx = bodies[i].x - bodies[j].x, dy = bodies[i].y - bodies[j].y, dz = bodies[i].z - bodies[j].z;
            f64 d2 = dx*dx + dy*dy + dz*dz + 0.01, mag = dt / (d2 * fsqrt(d2));
            bodies[i].vx -= dx * bodies[j].m * mag; bodies[i].vy -= dy * bodies[j].m * mag; bodies[i].vz -= dz * bodies[j].m * mag;
            bodies[j].vx += dx * bodies[i].m * mag; bodies[j].vy += dy * bodies[i].m * mag; bodies[j].vz += dz * bodies[i].m * mag;
        }
        for (int i = 0; i < NB; i++) { bodies[i].x += dt * bodies[i].vx; bodies[i].y += dt * bodies[i].vy; bodies[i].z += dt * bodies[i].vz; }
    }
    f64 e = 0; for (int i = 0; i < NB; i++) e += bodies[i].x + bodies[i].y + bodies[i].z;
    return (u32)(i64)(e * 1000);
}
