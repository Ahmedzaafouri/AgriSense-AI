package com.example.smartdev.ui

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.example.smartdev.data.DashboardData
import com.example.smartdev.data.GreenhouseRepository
import kotlinx.coroutines.flow.StateFlow

class DashboardViewModel : ViewModel() {
    private val repository = GreenhouseRepository(viewModelScope)

    val data: StateFlow<DashboardData> = repository.data

    init {
        repository.start()
    }

    override fun onCleared() {
        repository.stop()
    }
}
