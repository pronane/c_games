"""BS-RoFormer inference code from ZFTurbo/Music-Source-Separation-Training (MIT).

Vendored so the Mega guitar checkpoint can run without installing that training
package. Architecture: Lu et al., BS-RoFormer. See LICENSE in this folder.
"""
from .bs_roformer import BSRoformer

__all__ = ['BSRoformer']
