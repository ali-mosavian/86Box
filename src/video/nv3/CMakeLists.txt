add_library(nv3card OBJECT
    nv3_card_api.cpp
    nv3_card.cpp
    nv3_pfifo.cpp
    nv3_pgraph.cpp
    nv3_pgraph_2d.cpp
    nv3_pgraph_d3d.cpp
    nv3_ramdac.cpp
)
target_link_libraries(86Box nv3card)
