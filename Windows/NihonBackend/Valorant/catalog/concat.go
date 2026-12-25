package catalog

// concat joins lists into a new one (slices.Concat needs Go 1.22).
func concat[T any](lists ...[]T) (out []T) {
	for _, list := range lists {
		out = append(out, list...)
	}
	return out
}
