/* CPU side: exact int8 reference, and a fast float product for training */
#include "mdla5.h"
void ref(const int8_t *a, const int8_t *b, int8_t *o, int m, int n, int k, int mult, unsigned shift)
{
	for (int i = 0; i < m; i++)
		for (int j = 0; j < n; j++) {
			int32_t s = 0;
			for (int x = 0; x < k; x++) s += a[i * k + x] * b[j * k + x];
			o[i * n + j] = mdla5_requant_i8(s, mult, shift);
		}
}
void mm(const float *restrict a, const float *restrict b, float *restrict o, int m, int k, int n)
{
#pragma omp parallel for num_threads(4)
	for (int i = 0; i < m; i++) {
		float *restrict r = o + (long)i * n;
		for (int j = 0; j < n; j++) r[j] = 0;
		for (int p = 0; p < k; p++) {
			float v = a[(long)i * k + p];
			if (v != 0)
				for (int j = 0; j < n; j++) r[j] += v * b[(long)p * n + j];
		}
	}
}
